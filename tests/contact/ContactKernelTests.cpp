#include "ContactSolverInternal.h"
#include <Eigen/Dense>
#include <gtest/gtest.h>
#include <format>
#include <numeric>
#include <utility>

namespace
{
using namespace HibikiPhysics;
using namespace ContactDetail;

TEST(ContactKernel, FixedChartNormalSlipAndCoupledDirectionalDerivatives)
{
	const Transform start({3, -1, 2}, ToQuat(Exp({0.3, -0.2, 0.1})));
	const Transform pose({3.002, -1.02, 1.99}, ToQuat(Exp({0.1, 0.08, 0.03})) * start.GetRotation());
	ContactSample	s;
	s.mLocalAnchor = {0.3, -0.2, 0.4};
	s.mStartPointWorld = start.TransformPoint(s.mLocalAnchor);
	const Quat frame = ToQuat(Exp({0.2, 0.4, 0.5}));
	s.mNormalWorld = frame.Rotate({0, 0, 1});
	s.mTangentsWorld = {frame.Rotate({1, 0, 0}), frame.Rotate({0, 1, 0})};
	s.mStiffness = 73;
	s.mFrictionCoefficient = 0.5;
	s.mRho = 2;
	ContactStepInput input;
	input.mStartPose = start;
	input.mSmoothPotential = [](const Transform &)
	{ return RigidPotentialEvaluation{}; };
	const Vec3	 dx{0.2, -0.1, 0.35}, w{0.4, 0.2, -0.1};
	const Vector dir{dx.mX, dx.mY, dx.mZ, w.mX, w.mY, w.mZ, -0.2, 0.3};
	double		 gradientError = 0, hvpError = 0, mixedError = 0;
	for (double gap : {-0.5, 0.5})
		for (double frozen : {0.2, 10.0})
		{
			s.mStartGap = gap;
			const std::vector<FrozenPoint> points{{s, frozen, ContactBranch::Interior}};
			const ContactPair			   lambda{0.5, -0.2};
			const auto					   at = [&](double h)
			{
				const Transform q(pose.GetPosition() + h * dx, ToQuat(Exp(h * w)) * pose.GetRotation());
				auto			value = Assemble(input, {}, points, {q, {{lambda[0] + dir[6] * h, lambda[1] + dir[7] * h}}}).value();
				// Pull back the rotation covector to the chart at pose.
				const Vec3	 g{value.mResidual[3], value.mResidual[4], value.mResidual[5]};
				const auto	 phi = h * w;
				const double t = phi.Length();
				const double a = 0.5 - t * t / 24, b = 1.0 / 6 - t * t / 120;
				const auto	 pulled = g - a * phi.Cross(g) + b * phi.Cross(phi.Cross(g));
				value.mResidual[3] = pulled.mX;
				value.mResidual[4] = pulled.mY;
				value.mResidual[5] = pulled.mZ;
				return value;
			};
			const auto center = at(0);
			const auto geo = EvaluatePoint(start, pose, s);
			const auto arm = pose.TransformDirection(s.mLocalAnchor);
			const auto force = s.mNormalWorld * geo.mLoad - s.mTangentsWorld[0] * lambda[0] - s.mTangentsWorld[1] * lambda[1];
			const Vec3 gf{center.mResidual[0], center.mResidual[1], center.mResidual[2]};
			const Vec3 gt{center.mResidual[3], center.mResidual[4], center.mResidual[5]};
			EXPECT_LT((gf + force).Length(), 1e-12);
			EXPECT_LT((gt + arm.Cross(force)).Length(), 1e-12);
			for (double h : {1e-4, 1e-5, 1e-6})
			{
				const auto material = [&](double offset)
				{
					// Independently project the displaced material point onto the plane frame.
					const Transform trial(pose.GetPosition() + offset * dx, ToQuat(Exp(offset * w)) * pose.GetRotation());
					return trial.TransformPoint(s.mLocalAnchor) - s.mStartPointWorld;
				};
				for (const auto tangent : s.mTangentsWorld)
				{
					const double slipDerivative = tangent.Dot(material(h) - material(-h)) / (2 * h);
					const auto	 j = Jacobian(arm, tangent);
					const double exactSlip = std::inner_product(j.begin(), j.end(), dir.begin(), 0.);
					EXPECT_NEAR(slipDerivative, exactSlip, 1e-7);
					// The centered second differences resolve curvature above cancellation noise.
					if (h == 1e-4)
					{
						const double curvature = tangent.Dot(material(h) - 2 * material(0) + material(-h)) / (h * h);
						EXPECT_NEAR(curvature, w.Dot(Curvature(arm, tangent) * w), 1e-6);
					}
				}
				const auto	 plus = at(h), minus = at(-h);
				const auto	 derivative = (plus.mEnergy - minus.mEnergy) / (2 * h);
				const double exact = -geo.mLoad * s.mNormalWorld.Dot(dx + w.Cross(arm));
				gradientError = std::max(gradientError, std::abs(derivative - exact) / std::max(1.0, std::abs(exact)));
				for (std::size_t i = 0; i < 8; ++i)
				{
					double analytic = 0;
					for (std::size_t j = 0; j < 8; ++j)
						analytic += center.mJacobian(i, j) * dir[j];
					const double fd = (plus.mResidual[i] - minus.mResidual[i]) / (2 * h);
					hvpError = std::max(hvpError, std::abs(fd - analytic) / std::max(1.0, std::abs(analytic)));
				}
			}
			const auto normalEnergy = [&](double x, double theta)
			{ return EvaluatePoint(start, {pose.GetPosition() + x * dx, ToQuat(Exp(theta * w)) * pose.GetRotation()}, s).mEnergy; };
			constexpr double h = 2e-4;
			const double	 mixed = (normalEnergy(h, h) - normalEnergy(h, -h) - normalEnergy(-h, h) + normalEnergy(-h, -h)) / (4 * h * h);
			mixedError = std::max(mixedError, std::abs(mixed - geo.mCurvature * dx.Dot(s.mNormalWorld) * w.Cross(arm).Dot(s.mNormalWorld)));
		}
	EXPECT_LT(gradientError, 1e-7);
	EXPECT_LT(hvpError, 1e-6);
	EXPECT_LT(mixedError, 1e-6);
	RecordProperty("gradient_error", std::format("{:.6g}", gradientError));
	RecordProperty("hvp_error", std::format("{:.6g}", hvpError));
	RecordProperty("mixed_error", std::format("{:.6g}", mixedError));
	s.mStartGap = 0;
	EXPECT_EQ(EvaluatePoint(start, start, s).mCurvature, 0);
	for (double delta : {-1e-8, 1e-8})
	{
		s.mStartGap = delta;
		const auto g = EvaluatePoint(start, start, s);
		EXPECT_DOUBLE_EQ(g.mCurvature, delta < 0 ? s.mStiffness : 0);
		EXPECT_LE(g.mLoad, 1e-8 * s.mStiffness);
	}
}

TEST(ContactKernel, DiskValuesClarkeEndpointsAndOneSidedDirections)
{
	for (auto y : {ContactPair{}, ContactPair{1, 2}})
	{
		const auto disk = Project(y, 0, 0, true);
		EXPECT_EQ(disk.mBranch, ContactBranch::ZeroRadius);
		EXPECT_EQ(disk.mValue, ContactPair{});
		EXPECT_EQ(disk.mDerivative[0], ContactPair{});
		EXPECT_EQ(disk.mDerivative[1], ContactPair{});
	}
	EXPECT_EQ(Project({}, 1, 0, true).mBranch, ContactBranch::Interior);
	EXPECT_EQ(Project({0.2, 0.3}, 1, 0, true).mValue, (ContactPair{0.2, 0.3}));
	const auto outside = Project({3, 4}, 2, 0, false);
	EXPECT_NEAR(outside.mValue[0], 1.2, 1e-14);
	EXPECT_NEAR(outside.mDerivative[0][1], -0.4 * 0.6 * 0.8, 1e-14);
	const double h = 1e-7;
	for (bool exterior : {false, true})
	{
		const auto disk = Project({1, 0}, 1, 0, exterior);
		EXPECT_EQ(disk.mBranch, exterior ? ContactBranch::BoundaryExterior : ContactBranch::BoundaryInterior);
		for (const auto dir : {ContactPair{exterior ? 1.0 : -1.0, 0}, ContactPair{0, 1}})
		{
			const auto fd = Project({1 + h * dir[0], h * dir[1]}, 1, 0, false);
			for (std::size_t i = 0; i < 2; ++i)
				EXPECT_NEAR((fd.mValue[i] - disk.mValue[i]) / h, disk.mDerivative[i][0] * dir[0] + disk.mDerivative[i][1] * dir[1], h);
		}
	}
	const auto near = Project({1 + 1e-10, 0}, 1, 1e-8, false);
	EXPECT_EQ(near.mBranch, ContactBranch::BoundaryInterior);
	EXPECT_DOUBLE_EQ(near.mValue[0], 1);
	const auto left = Project({1, 0}, 1, 0, false), right = Project({1, 0}, 1, 0, true);
	EXPECT_DOUBLE_EQ(0.25 * left.mDerivative[0][0] + 0.75 * right.mDerivative[0][0], 0.25);
}

TEST(ContactLinear, RankResidualAndMinimumNormAgainstEigen)
{
	for (double small : {0.0, 1e-14, 1e-6, 1.0})
		for (bool zero : {false, true})
		{
			Eigen::Matrix3d a;
			a << 0, 2, 1, 0, 0, small, 3, 0, 0;
			if (zero)
				a.setZero();
			Matrix m(3);
			for (std::size_t i = 0; i < 3; ++i)
				for (std::size_t j = 0; j < 3; ++j)
					m(i, j) = a(i, j);
			ContactSolveOptions o;
			o.mRankRelativeTolerance = 1e-10;
			const auto f = Factor(m, o);
			ASSERT_TRUE(f);
			Eigen::JacobiSVD<Eigen::Matrix3d, Eigen::ComputeFullU | Eigen::ComputeFullV> svd(a);
			svd.setThreshold(o.mRankRelativeTolerance);
			EXPECT_EQ(f->mInfo.mRank, static_cast<std::size_t>(svd.rank()));
			for (double v : {0.0, 0.5})
			{
				const Vector		  rhs{1, v, 2};
				const auto			  x = Direction(*f, rhs, 0);
				const Eigen::Vector3d reference = svd.solve(Eigen::Vector3d(1, v, 2));
				EXPECT_LE((Eigen::Map<const Eigen::Vector3d>(x.data()) - reference).norm(), 1e-9 * std::max(1.0, reference.norm()));
				EXPECT_NEAR(LinearResidual(m, x, rhs, 1), (a * reference - Eigen::Vector3d(1, v, 2)).norm(), 1e-8);
				const auto damped = Direction(*f, rhs, 0.1);
				const auto stationarity = (a.transpose() * (a * Eigen::Map<const Eigen::Vector3d>(damped.data()) - Eigen::Vector3d(1, v, 2)) + 0.1 * Eigen::Map<const Eigen::Vector3d>(damped.data())).eval();
				EXPECT_LT(stationarity.norm(), 1e-10);
			}
			o.mMaxSvdSweeps = 1;
			if (!zero)
				EXPECT_FALSE(Factor(m, o));
		}
	EXPECT_FALSE(ValidDimension(std::numeric_limits<std::size_t>::max()));
}

TEST(ContactLinear, UniformScalingAndColumnPermutationPreserveMinimumNorm)
{
	for (double scale : {1e-200, 1e200})
		for (bool swapped : {false, true})
		{
			Matrix m(2);
			m(0, 0) = scale * (swapped ? 2 : -1);
			m(0, 1) = scale * (swapped ? -1 : 2);
			const auto f = Factor(m, {});
			ASSERT_TRUE(f);
			ASSERT_EQ(f->mInfo.mRank, 1u);
			const Vector rhs{scale, 0};
			const auto	 step = Direction(*f, rhs, 0);
			EXPECT_NEAR(step[0], swapped ? 0.4 : -0.2, 1e-14);
			EXPECT_NEAR(step[1], swapped ? -0.2 : 0.4, 1e-14);
			EXPECT_LT(LinearResidual(m, step, rhs, 1) / scale, 1e-14);
		}
}

TEST(ContactLinear, DampedRankOneStepStaysInRowSpace)
{
	const Vector rhs{1, 0};
	// Exercise a resolvable rotation and a column below the scaled square-norm floor.
	for (const auto &[small, damping] : {std::pair{1e-16, 1e-32}, std::pair{1e-160, 1e-300}})
		for (const bool swapped : {false, true})
		{
			Matrix matrix(2);
			matrix(0, 0) = swapped ? small : 1;
			matrix(0, 1) = swapped ? 1 : small;
			const auto factors = Factor(matrix, {});
			ASSERT_TRUE(factors);
			ASSERT_EQ(factors->mInfo.mRank, 1u);
			const auto step = Direction(*factors, rhs, damping);
			// For a single nonzero row a and rhs (1, 0), x = a / (a.a + damping).
			const double denominator = 1 + small * small + damping;
			for (std::size_t j = 0; j < 2; ++j)
				EXPECT_NEAR(step[j], matrix(0, j) / denominator, 4 * std::numeric_limits<double>::epsilon() * matrix(0, j) + 1e-160);
			EXPECT_NEAR(LinearResidual(matrix, step, rhs, 1), damping / denominator, 1e-15);
			EXPECT_NEAR(Norm(step), std::hypot(1.0, small) / denominator, 1e-15);
		}
}
} // namespace
