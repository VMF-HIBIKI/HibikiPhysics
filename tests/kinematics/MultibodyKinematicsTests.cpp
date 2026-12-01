#include <HibikiPhysics/MultibodyKinematics.h>

#include <Eigen/Geometry>
#include <Eigen/SVD>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <future>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numbers>

namespace
{
using namespace HibikiPhysics;
using Vector = Eigen::Vector3d;
using Rotation = Eigen::Quaterniond;
using Pose = Eigen::Isometry3d;

Vector EigenVector(Vec3 v)
{
	return {v.mX, v.mY, v.mZ};
}
Vec3 VectorOf(const Vector &v)
{
	return {v.x(), v.y(), v.z()};
}
Rotation EigenRotation(Quat q)
{
	const auto [w, x, y, z] = q.ToWXYZ();
	return {w, x, y, z};
}
Pose At(const Vector &p, const Rotation &q = Rotation::Identity())
{
	Pose result = Pose::Identity();
	result.linear() = q.toRotationMatrix();
	result.translation() = p;
	return result;
}
Pose EigenPose(const Transform &t)
{
	return At(EigenVector(t.GetPosition()), EigenRotation(t.GetRotation()));
}
Transform PublicPose(const Pose &t)
{
	const Rotation q(t.linear());
	return {VectorOf(t.translation()), Quat::FromWXYZ({q.w(), q.x(), q.y(), q.z()})};
}
Rotation Turn(double angle, const Vector &axis = Vector::UnitZ())
{
	return Rotation(Eigen::AngleAxisd(angle, axis.normalized()));
}
Vector Direction(double angle)
{
	return {std::cos(angle), std::sin(angle), 0};
}
Pose Rod(const Vector &center, double angle)
{
	return At(center, Turn(angle));
}
Transform Offset(double x)
{
	return {{x, 0, 0}, {}};
}
TreeJoint Hinge(std::size_t parent, std::size_t child, double parentX, double childX)
{
	return {parent, child, JointKind::Revolute, Offset(parentX), Offset(childX), {0, 0, 1}};
}

std::unique_ptr<const CompiledMultibody> Build(const MultibodyDescription &description)
{
	CapabilityConfig config;
	config.Add(CpuMultibodyKinematicsPlugin());
	std::unique_ptr<const CompiledMultibody> compiled;
	auto									 plugin = MakePlugin([&](const MultibodyKinematicsProvider &p)
																 { compiled = p.Build(description); }, MultibodyKinematicsSlot());
	const auto								 context = config.Mount(plugin);
	return compiled;
}

Vector RotationVector(const Eigen::Matrix3d &r)
{
	const Eigen::AngleAxisd angleAxis(r);
	return angleAxis.axis() * angleAxis.angle();
}

MultibodyState Perturb(MultibodyState state, std::size_t column, double step)
{
	if (state.mFloatingRoot && column < 6)
	{
		Pose root = EigenPose(*state.mFloatingRoot);
		if (column < 3)
			root.translation()[static_cast<Eigen::Index>(column)] += step;
		else
			root.linear() = Turn(step, Vector::Unit(static_cast<Eigen::Index>(column - 3))).toRotationMatrix() * root.linear();
		state.mFloatingRoot = PublicPose(root);
	}
	else
		state.mJoints.at(column - (state.mFloatingRoot ? 6 : 0)) += step;
	return state;
}

class Mechanism : public testing::Test
{
  protected:
	double mPoseError = 0, mLinkRelative = 0, mClosureRelative = 0, mZeroAbsolute = 0;

	void TearDown() override
	{
		std::cout << std::scientific << std::setprecision(4) << "max FK=" << mPoseError << " A(relative)=" << mLinkRelative
				  << " G(relative)=" << mClosureRelative << " zero(absolute)=" << mZeroAbsolute << '\n';
	}

	template <int N>
	void CheckColumn(const Eigen::Matrix<double, N, 1> &fd, const std::vector<double> &matrix, std::size_t row, std::size_t columns, std::size_t column, double &maxRelative)
	{
		Eigen::Matrix<double, N, 1> analytic;
		for (int i = 0; i < N; ++i)
			analytic[i] = matrix.at((row + static_cast<std::size_t>(i)) * columns + column);
		SCOPED_TRACE(testing::Message() << "first row=" << row << " column=" << column << " h=1e-5 analytic=" << analytic.transpose() << " FD=" << fd.transpose());
		const double error = (analytic - fd).norm();
		// Zero blocks acquire round-off from subtracting independently evaluated poses.
		if (fd.norm() < 1e-9)
		{
			mZeroAbsolute = std::max(mZeroAbsolute, error);
			EXPECT_LE(error, 1e-9);
			EXPECT_LE(analytic.norm(), 1e-9);
		}
		else
		{
			maxRelative = std::max(maxRelative, error / fd.norm());
			EXPECT_LE(error / fd.norm(), 1e-7);
		}
		for (int i = 0; i < N; ++i)
			EXPECT_NEAR(analytic[i], fd[i], std::max(1e-9, 1e-7 * std::abs(fd[i])));
	}

	void Verify(const MultibodyDescription &description, const CompiledMultibody &model, const MultibodyState &state, const std::vector<Pose> &poses)
	{
		const auto		  result = model.Evaluate(state);
		const std::size_t d = model.GetTangentSize(), m = model.GetConstraintRowCount();
		SCOPED_TRACE(testing::Message() << "joints=" << testing::PrintToString(state.mJoints));
		ASSERT_EQ(result.mTangentSize, d);
		ASSERT_EQ(result.mConstraintRowCount, m);
		ASSERT_EQ(model.GetLinkCount(), poses.size());
		ASSERT_EQ(result.mLinkPoses.size(), poses.size());
		ASSERT_EQ(result.mLinkJacobians.size(), 6 * d * poses.size());
		ASSERT_EQ(result.mResidual.size(), m);
		ASSERT_EQ(result.mConstraintJacobian.size(), m * d);
		ASSERT_EQ(result.mClosureRows.size(), description.mClosures.size());
		for (std::size_t i = 0; i < poses.size(); ++i)
		{
			const double error = (EigenPose(result.mLinkPoses[i]).matrix() - poses[i].matrix()).cwiseAbs().maxCoeff();
			EXPECT_LE(error, 2e-13) << "link=" << i;
			mPoseError = std::max(mPoseError, error);
		}
		std::size_t nextRow = 0;
		for (std::size_t i = 0; i < description.mClosures.size(); ++i)
		{
			const auto &edge = description.mClosures[i];
			const auto	rows = model.GetClosureRows(i);
			ASSERT_EQ(rows.mFirst, nextRow);
			ASSERT_EQ(rows.mKind, edge.mKind);
			ASSERT_EQ(rows.mCount, edge.mKind == ClosureKind::Weld ? 6u : 3u);
			ASSERT_EQ(result.mClosureRows[i].mFirst, nextRow);
			const Pose a = poses[edge.mLinkA] * EigenPose(edge.mLinkAFromAnchor);
			const Pose b = poses[edge.mLinkB] * EigenPose(edge.mLinkBFromAnchor);
			auto	   compare = [&](const Vector &expected)
			{
				for (int axis = 0; axis < 3; ++axis)
					EXPECT_NEAR(result.mResidual.at(nextRow++), expected[axis], 2e-13) << "edge=" << i;
			};
			if (edge.mKind != ClosureKind::Orientation)
				compare(a.translation() - b.translation());
			if (edge.mKind != ClosureKind::Point)
				compare(RotationVector(b.linear().transpose() * a.linear()));
		}
		ASSERT_EQ(nextRow, m);

		constexpr double h = 1e-5;
		for (std::size_t k = 0; k < d; ++k)
		{
			const auto			plus = Perturb(state, k, h);
			const auto			minus = Perturb(state, k, -h);
			std::vector<double> delta(d);
			delta[k] = h;
			const auto updated = model.Retract(state, delta);
			EXPECT_EQ(plus.mJoints, updated.mJoints);
			if (state.mFloatingRoot)
				EXPECT_TRUE(EigenPose(*updated.mFloatingRoot).matrix().isApprox(EigenPose(*plus.mFloatingRoot).matrix(), 1e-14));
			const auto hi = model.Evaluate(plus);
			const auto lo = model.Evaluate(minus);
			for (std::size_t i = 0; i < poses.size(); ++i)
			{
				SCOPED_TRACE(testing::Message() << "link=" << i);
				const auto					p = EigenPose(hi.mLinkPoses[i]);
				const auto					n = EigenPose(lo.mLinkPoses[i]);
				Eigen::Matrix<double, 6, 1> fd;
				fd.head<3>() = (p.translation() - n.translation()) / (2 * h);
				fd.tail<3>() = RotationVector(p.linear() * n.linear().transpose()) / (2 * h);
				CheckColumn(fd, result.mLinkJacobians, 6 * i, d, k, mLinkRelative);
			}
			for (const auto &rows : result.mClosureRows)
				for (std::size_t r = rows.mFirst; r < rows.mFirst + rows.mCount; r += 3)
				{
					Vector fd;
					for (int i = 0; i < 3; ++i)
						fd[i] = (hi.mResidual[r + i] - lo.mResidual[r + i]) / (2 * h);
					CheckColumn(fd, result.mConstraintJacobian, r, d, k, mClosureRelative);
				}
		}
	}
};

TEST_F(Mechanism, PendulumWithFixedTip)
{
	MultibodyDescription desc;
	desc.mLinkCount = 3;
	desc.mJoints = {Hinge(0, 1, 0, -1), {1, 2, JointKind::Fixed, Offset(1), {}, {}}};
	const auto model = Build(desc);
	EXPECT_FALSE(model->GetJointColumn(1));
	for (double angle : {0.0, 0.6, std::numbers::pi, 4.0})
		Verify(desc, *model, {{}, {angle}}, {Pose::Identity(), Rod(Direction(angle), angle), Rod(2 * Direction(angle), angle)});
}

TEST(MultibodyNumerics, WorldTranslationPreservesJointAndAnchorLeverArms)
{
	MultibodyDescription desc;
	desc.mLinkCount = 3;
	desc.mJoints = {Hinge(0, 1, 0, -1), {1, 2, JointKind::Fixed, Offset(1), {}, {}}};
	desc.mClosures = {{2, 1, Offset(0.75), Offset(-0.5), ClosureKind::Point}};
	const auto centered = Build(desc);
	const auto state = centered->MakeDefaultState();
	const auto reference = centered->Evaluate(state);
	desc.mRootReferencePose = Offset(0x1p54);
	const auto translated = Build(desc);
	const auto result = translated->Evaluate(state);
	EXPECT_EQ(result.mLinkJacobians, reference.mLinkJacobians);
	EXPECT_EQ(result.mConstraintJacobian, reference.mConstraintJacobian);
	EXPECT_EQ(result.mResidual, reference.mResidual);
	constexpr double h = 1e-5;
	const auto		 plus = translated->Evaluate({{}, {h}});
	const auto		 minus = translated->Evaluate({{}, {-h}});
	for (std::size_t link : {1u, 2u})
	{
		const double velocity = result.mLinkJacobians[6 * link + 1];
		EXPECT_DOUBLE_EQ(velocity, static_cast<double>(link));
		EXPECT_NEAR(velocity, (plus.mLinkPoses[link].GetPosition().mY - minus.mLinkPoses[link].GetPosition().mY) / (2 * h), 1e-10);
	}
	EXPECT_DOUBLE_EQ(result.mConstraintJacobian[1], 2.25);
	EXPECT_NEAR(result.mConstraintJacobian[1], (plus.mResidual[1] - minus.mResidual[1]) / (2 * h), 1e-10);

	// Moving the hinge itself far from the root still leaves its local arms intact.
	desc.mRootReferencePose = {};
	desc.mJoints[0].mParentFromJoint = Offset(0x1p54);
	const auto distantHinge = Build(desc)->Evaluate(state);
	EXPECT_EQ(distantHinge.mLinkJacobians, reference.mLinkJacobians);
	EXPECT_EQ(distantHinge.mConstraintJacobian, reference.mConstraintJacobian);
	EXPECT_EQ(distantHinge.mResidual, reference.mResidual);
	desc.mRootReferencePose = Offset(-0x1p54);
	const auto backAtOrigin = Build(desc)->Evaluate(state);
	EXPECT_DOUBLE_EQ(backAtOrigin.mLinkPoses[1].GetPosition().mX, 1);
	EXPECT_DOUBLE_EQ(backAtOrigin.mLinkPoses[2].GetPosition().mX, 2);
}

TEST(MultibodyNumerics, FloatingSliderRetainsTravelBetweenLargeJointOffsets)
{
	MultibodyDescription desc;
	desc.mLinkCount = 2;
	desc.mBaseKind = BaseKind::FloatingBase;
	desc.mJoints = {{0, 1, JointKind::Prismatic, Offset(0x1p54), Offset(0x1p54), {1, 0, 0}}};
	desc.mClosures = {{1, 0, {}, {}, ClosureKind::Point}};
	const auto model = Build(desc);
	auto	   state = model->MakeDefaultState();
	state.mJoints = {1};
	const auto result = model->Evaluate(state);
	EXPECT_DOUBLE_EQ(result.mLinkPoses[1].GetPosition().mX, 1);
	EXPECT_DOUBLE_EQ(result.mResidual[0], 1);

	constexpr std::size_t rootRotationZ = 5;
	const double		  linkY = result.mLinkJacobians.at(7 * result.mTangentSize + rootRotationZ);
	const double		  constraintY = result.mConstraintJacobian.at(result.mTangentSize + rootRotationZ);
	EXPECT_DOUBLE_EQ(linkY, 1);
	EXPECT_DOUBLE_EQ(constraintY, 1);

	constexpr double	h = 1e-5;
	std::vector<double> delta(result.mTangentSize);
	delta[rootRotationZ] = h;
	const auto plus = model->Evaluate(model->Retract(state, delta));
	delta[rootRotationZ] = -h;
	const auto minus = model->Evaluate(model->Retract(state, delta));
	EXPECT_NEAR(linkY, (plus.mLinkPoses[1].GetPosition().mY - minus.mLinkPoses[1].GetPosition().mY) / (2 * h), 1e-10);
	EXPECT_NEAR(constraintY, (plus.mResidual[1] - minus.mResidual[1]) / (2 * h), 1e-10);
}

TEST_F(Mechanism, DoublePendulumInChildFirstOrder)
{
	MultibodyDescription desc;
	desc.mLinkCount = 3;
	desc.mRoot = 2;
	desc.mJoints = {Hinge(0, 1, 0.7, -0.6), Hinge(2, 0, 0, -0.7)};
	const auto model = Build(desc);
	ASSERT_EQ(model->GetJointColumn(0), 0u);
	ASSERT_EQ(model->GetJointColumn(1), 1u);
	const double a = 0.4, b = -0.8;
	Verify(desc, *model, {{}, {b, a}}, {Rod(0.7 * Direction(a), a), Rod(1.4 * Direction(a) + 0.6 * Direction(a + b), a + b), Pose::Identity()});
}

TEST_F(Mechanism, InclinedSlider)
{
	const Vector		 p(0.4, -0.2, 0.7);
	const auto			 rotation = Turn(0.8, {1, 2, -1});
	MultibodyDescription desc;
	desc.mLinkCount = 2;
	desc.mJoints = {{0, 1, JointKind::Prismatic, PublicPose(At(p, rotation)), Offset(-0.4), {1, 0, 0}}};
	const auto model = Build(desc);
	for (double q : {-0.5, 0.0, 0.75})
		Verify(desc, *model, {{}, {q}}, {Pose::Identity(), At(p + rotation * Vector(q + 0.4, 0, 0), rotation)});
}

TEST_F(Mechanism, FloatingBranchesAndOffsetClosures)
{
	const auto root = At({0.7, -0.5, 1.2}, Turn(0.8, {1, 2, 3}));
	const auto leftFrame = At({0.2, -0.3, 0.5}, Turn(0.4, Vector::UnitX()));
	const auto rightFrame = At({-0.3, 0.5, -0.1}, Turn(-0.7, Vector::UnitY()));
	const auto anchor = At({0.3, -0.1, 0.2}, Turn(0.5, {2, -1, 3}));
	const auto left = [&](double q) -> Pose
	{ return leftFrame * At(Vector::Zero(), Turn(q)) * At({0.5, 0, 0}); };
	const auto right = [&](double q) -> Pose
	{ return rightFrame * At({q, 0.2, 0}); };
	MultibodyDescription desc;
	desc.mLinkCount = 3;
	desc.mBaseKind = BaseKind::FloatingBase;
	desc.mRootReferencePose = PublicPose(root);
	desc.mJoints = {{0, 1, JointKind::Revolute, PublicPose(leftFrame), Offset(-0.5), {0, 0, 1}},
					{0, 2, JointKind::Prismatic, PublicPose(rightFrame), Transform({0, -0.2, 0}, {}), {1, 0, 0}}};
	const auto anchorB = PublicPose(right(0).inverse() * left(0) * anchor);
	for (auto kind : {ClosureKind::Weld, ClosureKind::Point, ClosureKind::Orientation})
		desc.mClosures.push_back({1, 2, PublicPose(anchor), anchorB, kind});
	const auto model = Build(desc);
	// Vary angle and slider independently: the small-angle log sample still has
	// a measurable point residual under common rotation of the two anchors.
	for (const auto &[q, slide] : std::array{std::pair{0.0, 0.0}, std::pair{2e-6, 0.3}, std::pair{0.67, -0.335}})
	{
		auto state = model->MakeDefaultState();
		state.mJoints = {q, slide};
		Verify(desc, *model, state, {root, root * left(q), root * right(slide)});
		const auto diag = model->Diagnose(state);
		EXPECT_EQ(diag.mConsistent, q == 0);
		EXPECT_EQ(diag.mClosureErrors[0].mOrientationExceeded, q != 0);
	}

	// Rotate B about a different axis as well, so the relative log and
	// its left increments are nonparallel at the deformed weld.
	desc.mJoints[1].mKind = JointKind::Revolute;
	const auto twoHinges = Build(desc);
	auto	   state = twoHinges->MakeDefaultState();
	state.mJoints = {0.51, -0.83};
	const Pose rightPose = rightFrame * At(Vector::Zero(), Turn(-0.83, Vector::UnitX())) * At({0, 0.2, 0});
	Verify(desc, *twoHinges, state, {root, root * left(0.51), root * rightPose});
}

void ExpectRank(const CompiledMultibody &model, const MultibodyState &state, std::size_t expected, KinematicsDiagnosticOptions options = {})
{
	const auto result = model.Evaluate(state);
	const auto report = model.Diagnose(state, options);
	ASSERT_EQ(report.mRank, expected);
	ASSERT_EQ(report.mIndependentRows.size(), expected);
	EXPECT_EQ(report.mDependentRowCount, result.mConstraintRowCount - expected);
	EXPECT_EQ(report.mNullity, result.mTangentSize - expected);
	Eigen::MatrixXd matrix(result.mConstraintRowCount, result.mTangentSize);
	for (std::size_t i = 0; i < result.mConstraintRowCount; ++i)
		for (std::size_t j = 0; j < result.mTangentSize; ++j)
			matrix(i, j) = result.mConstraintJacobian[i * result.mTangentSize + j] * (options.mRowScales.empty() ? 1 : options.mRowScales[i]) * (options.mColumnScales.empty() ? 1 : options.mColumnScales[j]);
	const Eigen::JacobiSVD<Eigen::MatrixXd> svd(matrix);
	EXPECT_EQ(static_cast<std::size_t>((svd.singularValues().array() > report.mThreshold).count()), expected);
}

TEST_F(Mechanism, FourBar)
{
	const double		 a = 1, b = 1.5;
	MultibodyDescription desc;
	desc.mLinkCount = 4;
	desc.mJoints = {Hinge(0, 1, 0, -a / 2), Hinge(1, 2, a / 2, -b / 2), Hinge(0, 3, b, -a / 2)};
	desc.mClosures = {{2, 3, Offset(b / 2), Offset(a / 2), ClosureKind::Point}};
	const auto model = Build(desc);
	for (double t : {0.7, 0.0})
	{
		const MultibodyState state{{}, {t, -t, t}};
		Verify(desc, *model, state, {Pose::Identity(), Rod(a / 2 * Direction(t), t), Rod(a * Direction(t) + b / 2 * Direction(0), 0), Rod(b * Direction(0) + a / 2 * Direction(t), t)});
		KinematicsDiagnosticOptions options;
		options.mExpectedRegularRank = 2;
		options.mRowScales = {2, 0.7, 3};
		options.mColumnScales = {0.5, 1.2, 0.8};
		ExpectRank(*model, state, t == 0 ? 1 : 2, options);
		const auto diag = model->Diagnose(state, options);
		EXPECT_TRUE(diag.mConsistent);
		EXPECT_EQ(diag.mRankDrop, t == 0);
		EXPECT_EQ(diag.mDependentRows.back(), 2u);
	}
}

TEST_F(Mechanism, CrankSliderBothAssemblyBranches)
{
	const double		 a = 0.8, b = 1.4, angle = 0.6;
	MultibodyDescription desc;
	desc.mLinkCount = 4;
	desc.mJoints = {Hinge(0, 1, 0, -a / 2), Hinge(1, 2, a / 2, -b / 2), {0, 3, JointKind::Prismatic, {}, {}, {1, 0, 0}}};
	desc.mClosures = {{2, 3, Offset(b / 2), {}, ClosureKind::Point}};
	const auto	 model = Build(desc);
	const double phi = std::asin(-a * std::sin(angle) / b);
	for (double rodAngle : {phi, std::numbers::pi - phi})
		for (double error : {0.0, 0.2})
		{
			const double		 slide = a * std::cos(angle) + b * std::cos(rodAngle) + error;
			const MultibodyState state{{}, {angle, rodAngle - angle, slide}};
			Verify(desc, *model, state, {Pose::Identity(), Rod(a / 2 * Direction(angle), angle), Rod(a * Direction(angle) + b / 2 * Direction(rodAngle), rodAngle), At({slide, 0, 0})});
			ExpectRank(*model, state, 2);
			const auto diag = model->Diagnose(state);
			EXPECT_EQ(diag.mConsistent, error == 0);
			EXPECT_EQ(diag.mClosureErrors[0].mPositionExceeded, error != 0);
			EXPECT_NEAR(*diag.mClosureErrors[0].mPositionNorm, error, 1e-14);
			EXPECT_FALSE(diag.mRankDrop.has_value());
		}
}
TEST_F(Mechanism, RootOnlyAndFixedTree)
{
	MultibodyDescription desc;
	desc.mRootReferencePose = PublicPose(At({1, -2, 3}, Turn(0.3, {1, 2, 3})));
	for (auto kind : {BaseKind::FixedBase, BaseKind::FloatingBase})
	{
		desc.mBaseKind = kind;
		const auto model = Build(desc);
		const auto state = model->MakeDefaultState();
		Verify(desc, *model, state, {EigenPose(desc.mRootReferencePose)});
		const auto report = model->Diagnose(state);
		EXPECT_EQ(report.mRank, 0u);
		EXPECT_EQ(report.mNullity, model->GetTangentSize());
	}
	desc.mBaseKind = BaseKind::FixedBase;
	desc.mLinkCount = 2;
	desc.mJoints.push_back({0, 1, JointKind::Fixed, Offset(1), {}, {std::numeric_limits<double>::quiet_NaN(), 0, 0}});
	desc.mClosures.push_back({0, 1, {}, {}, ClosureKind::Weld});
	const auto fixed = Build(desc);
	const auto state = fixed->MakeDefaultState();
	Verify(desc, *fixed, state, {EigenPose(desc.mRootReferencePose), EigenPose(desc.mRootReferencePose) * At({1, 0, 0})});
	const auto diag = fixed->Diagnose(state);
	EXPECT_EQ(diag.mRank, 0u);
	EXPECT_EQ(diag.mDependentRows.size(), 6u);
	EXPECT_FALSE(diag.mConsistent);
}

template <class Kind>
constexpr Kind UnknownKind()
{
	// Inject an unrecognized enumerator to exercise the public Build validation.
	return static_cast<Kind>(9); // NOLINT(clang-analyzer-optin.core.EnumCastOutOfRange)
}

TEST(MultibodyValidation, Topology)
{
	MultibodyDescription desc;
	desc.mLinkCount = 0;
	EXPECT_THROW((void)Build(desc), std::invalid_argument);
	desc.mLinkCount = std::numeric_limits<std::size_t>::max();
	EXPECT_THROW((void)Build(desc), std::length_error);
	desc.mLinkCount = 4;
	desc.mRoot = 4;
	EXPECT_THROW((void)Build(desc), std::invalid_argument);
	desc.mRoot = 0;
	EXPECT_THROW((void)Build(desc), std::invalid_argument);
	for (const auto &edges : std::vector<std::vector<TreeJoint>>{
			 {Hinge(4, 1, 0, 0), Hinge(1, 2, 0, 0), Hinge(1, 3, 0, 0)},
			 {Hinge(0, 4, 0, 0), Hinge(1, 2, 0, 0), Hinge(1, 3, 0, 0)},
			 {Hinge(1, 1, 0, 0), Hinge(1, 2, 0, 0), Hinge(1, 3, 0, 0)},
			 {Hinge(0, 1, 0, 0), Hinge(2, 1, 0, 0), Hinge(1, 3, 0, 0)},
			 {Hinge(1, 0, 0, 0), Hinge(1, 2, 0, 0), Hinge(1, 3, 0, 0)},
			 {Hinge(0, 1, 0, 0), Hinge(2, 3, 0, 0), Hinge(3, 2, 0, 0)}})
	{
		desc.mJoints = edges;
		EXPECT_THROW((void)Build(desc), std::invalid_argument);
	}
	desc.mLinkCount = 2;
	desc.mJoints = {Hinge(0, 1, 0, 0)};
	for (Vec3 axis : {Vec3{}, Vec3{2, 0, 0}, Vec3{0, std::numeric_limits<double>::quiet_NaN(), 0}})
	{
		desc.mJoints[0].mAxis = axis;
		EXPECT_THROW((void)Build(desc), std::invalid_argument);
	}
	desc.mJoints[0].mAxis = {0, 0, 1};
	desc.mJoints[0].mKind = UnknownKind<JointKind>();
	EXPECT_THROW((void)Build(desc), std::invalid_argument);
	desc.mJoints[0].mKind = JointKind::Fixed;
	desc.mBaseKind = UnknownKind<BaseKind>();
	EXPECT_THROW((void)Build(desc), std::invalid_argument);
	desc.mBaseKind = BaseKind::FixedBase;
	for (ClosureEdge edge : {ClosureEdge{0, 4, {}, {}, ClosureKind::Point}, ClosureEdge{1, 1, {}, {}, ClosureKind::Weld}, ClosureEdge{0, 1, {}, {}, UnknownKind<ClosureKind>()}})
	{
		desc.mClosures = {edge};
		EXPECT_THROW((void)Build(desc), std::invalid_argument);
	}
}

TEST(MultibodyValidation, StatesIncrementsAndOverflow)
{
	MultibodyDescription desc;
	desc.mLinkCount = 2;
	desc.mJoints = {Hinge(0, 1, 0, 0)};
	const auto model = Build(desc);
	const auto state = model->MakeDefaultState();
	EXPECT_THROW((void)model->Evaluate({{}, {}}), std::invalid_argument);
	EXPECT_THROW((void)model->Evaluate({Transform{}, {0}}), std::invalid_argument);
	EXPECT_THROW((void)model->Evaluate({{}, {std::numeric_limits<double>::infinity()}}), std::invalid_argument);
	EXPECT_THROW((void)model->Retract(state, {}), std::invalid_argument);
	EXPECT_THROW((void)model->Retract(state, std::array{std::numeric_limits<double>::quiet_NaN()}), std::invalid_argument);
	const double huge = std::numeric_limits<double>::max();
	EXPECT_THROW((void)model->Retract({{}, {huge}}, std::array{huge}), std::overflow_error);
	desc.mBaseKind = BaseKind::FloatingBase;
	const auto floating = Build(desc);
	EXPECT_THROW((void)floating->Evaluate(state), std::invalid_argument);
	// Finite individual poses with opposite near-maximum x coordinates overflow a point residual.
	desc.mBaseKind = BaseKind::FixedBase;
	desc.mJoints[0].mKind = JointKind::Fixed;
	desc.mClosures = {{0, 1, Offset(huge), Offset(-huge), ClosureKind::Point}};
	const auto overflow = Build(desc);
	EXPECT_THROW((void)overflow->Evaluate(overflow->MakeDefaultState()), std::overflow_error);
}

TEST(MultibodyNumerics, ReciprocalScalesPreservePivotAndRank)
{
	for (const auto &[arm, rowScale, columnScale] : std::array{std::array{1e-150, 1e-200, 1e200}, std::array{1e150, 1e200, 1e-200}})
	{
		SCOPED_TRACE(arm);
		MultibodyDescription desc;
		desc.mLinkCount = 2;
		desc.mJoints = {Hinge(0, 1, 0, -arm)};
		desc.mClosures = {{1, 0, {}, {}, ClosureKind::Point}};
		const auto					model = Build(desc);
		const auto					state = model->MakeDefaultState();
		KinematicsDiagnosticOptions options;
		options.mExpectedRegularRank = 1;
		const auto unscaled = model->Diagnose(state, options);
		ASSERT_EQ(unscaled.mRank, 1u);
		ASSERT_DOUBLE_EQ(unscaled.mPivotMagnitudes.at(0), arm);
		options.mRowScales.assign(3, rowScale);
		options.mColumnScales = {columnScale};
		const auto scaled = model->Diagnose(state, options);
		EXPECT_EQ(scaled.mRankDrop, false);
		EXPECT_EQ(scaled.mIndependentRows, unscaled.mIndependentRows);
		ASSERT_EQ(scaled.mRank, 1u);
		EXPECT_DOUBLE_EQ(scaled.mPivotMagnitudes.at(0), arm);
		if (arm > 1)
		{
			options.mColumnScales = {1};
			EXPECT_THROW((void)model->Diagnose(state, options), std::overflow_error);
		}
	}
}

TEST(MultibodyValidation, DuplicateRowsAndDiagnosticThresholds)
{
	MultibodyDescription desc;
	desc.mLinkCount = 2;
	desc.mJoints = {Hinge(0, 1, 0, -1)};
	desc.mClosures = {{1, 0, {}, {}, ClosureKind::Point}};
	desc.mClosures.push_back(desc.mClosures.front());
	const auto model = Build(desc);
	const auto state = model->MakeDefaultState();
	const auto before = model->Evaluate(state);
	const auto diag = model->Diagnose(state);
	EXPECT_EQ(diag.mIndependentRows, (std::vector<std::size_t>{1}));
	EXPECT_EQ(diag.mDependentRows.size(), 5u);
	EXPECT_EQ(diag.mPivotMagnitudes, (std::vector<double>{1}));
	EXPECT_EQ(diag.mResidual, before.mResidual);
	ExpectRank(*model, state, 1);
	KinematicsDiagnosticOptions options;
	options.mRankAbs = 1;
	options.mPositionTolerance = 1;
	const auto thresholded = model->Diagnose(state, options);
	EXPECT_TRUE(thresholded.mConsistent);
	EXPECT_EQ(thresholded.mRank, 0u);
	EXPECT_EQ(model->Evaluate(state).mConstraintJacobian, before.mConstraintJacobian);
	options.mColumnScales = {0};
	EXPECT_THROW((void)model->Diagnose(state, options), std::invalid_argument);
	options.mColumnScales = {1, 2};
	EXPECT_THROW((void)model->Diagnose(state, options), std::invalid_argument);
	options.mColumnScales.clear();
	options.mRowScales.assign(6, std::numeric_limits<double>::infinity());
	EXPECT_THROW((void)model->Diagnose(state, options), std::invalid_argument);
	options.mRowScales.clear();
	options.mExpectedRegularRank = 2;
	EXPECT_THROW((void)model->Diagnose(state, options), std::invalid_argument);
	options.mExpectedRegularRank.reset();
	options.mRankRel = -1;
	EXPECT_THROW((void)model->Diagnose(state, options), std::invalid_argument);
}

TEST_F(Mechanism, QuaternionSignSmallAngleAndPiCut)
{
	MultibodyDescription desc;
	desc.mLinkCount = 2;
	desc.mJoints = {Hinge(0, 1, 0, 0)};
	desc.mClosures = {{1, 0, {}, {}, ClosureKind::Orientation}};
	for (double sign : {-1.0, 1.0})
	{
		desc.mClosures[0].mLinkAFromAnchor = Transform({}, Quat::FromXYZW({0, 0, 0, sign}));
		const auto model = Build(desc);
		for (double angle : {1e-9, 0.0005, -0.63})
			Verify(desc, *model, {{}, {angle}}, {Pose::Identity(), Rod(Vector::Zero(), angle)});
		for (double angle : {std::numbers::pi, std::numbers::pi - 0.5e-8})
			EXPECT_THROW((void)model->Evaluate({{}, {angle}}), std::domain_error);
		EXPECT_NO_THROW((void)model->Evaluate({{}, {std::numbers::pi - 2e-8}}));
	}
	desc.mClosures[0].mKind = ClosureKind::Point;
	const auto point = Build(desc);
	EXPECT_NO_THROW((void)point->Evaluate({{}, {std::numbers::pi}}));
}

TEST(MultibodyValidation, ConcurrentOwnedEvaluationsAndPluginFailures)
{
	CapabilityConfig empty;
	auto			 consumer = MakePlugin([](const MultibodyKinematicsProvider &) {}, MultibodyKinematicsSlot());
	EXPECT_THROW((void)empty.Mount(consumer), std::invalid_argument);
	empty.Add(CpuMultibodyKinematicsPlugin());
	empty.Replace(CpuMultibodyKinematicsPlugin());
	EXPECT_THROW(empty.Replace(CpuMultibodyKinematicsPlugin()), std::invalid_argument);
	auto owned = []
	{
		MultibodyDescription desc;
		desc.mLinkCount = 2;
		desc.mJoints = {Hinge(0, 1, 0, -1)};
		return Build(desc);
	}();
	auto run = [&](double q)
	{ return owned->Evaluate({{}, {q}}); };
	auto first = std::async(std::launch::async, run, 0.4);
	auto second = std::async(std::launch::async, run, 0.9);
	EXPECT_NEAR(first.get().mLinkPoses[1].GetPosition().mY, std::sin(0.4), 1e-14);
	EXPECT_NEAR(second.get().mLinkPoses[1].GetPosition().mY, std::sin(0.9), 1e-14);
}
} // namespace
