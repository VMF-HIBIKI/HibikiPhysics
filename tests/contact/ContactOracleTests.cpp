#include "ContactFixture.h"
#include <Eigen/Dense>
#include <format>

namespace
{
using namespace ContactTest;
using V = Eigen::VectorXd;
using M = Eigen::MatrixXd;
using V3 = Eigen::Vector3d;
V3 Vector(Vec3 v)
{
	return {v.mX, v.mY, v.mZ};
}
struct Reference
{
	V				mPose;
	V3				mForce, mTorque;
	std::vector<V3> mSlips;
};
struct Material
{
	V3							arm, normal, slip;
	Eigen::Matrix<double, 3, 2> tangents;
	double						load, cap;
};
std::vector<Material> Geometry(const std::vector<ContactSample> &samples, const V &q)
{
	// The oracle fixtures have identity step-start orientation. Recompute every
	// material point and load, including perturbed poses in the numerical Jacobian.
	const V3		rotation = q.segment<3>(3);
	Eigen::Matrix3d r = Eigen::Matrix3d::Identity();
	if (rotation.norm() > 0)
		r = Eigen::AngleAxisd(rotation.norm(), rotation.normalized()).toRotationMatrix();
	std::vector<Material> materials;
	for (const auto &s : samples)
	{
		Material p;
		const V3 anchor = Vector(s.mLocalAnchor);
		p.arm = r * anchor;
		p.normal = Vector(s.mNormalWorld);
		const V3 displacement = q.head<3>() + p.arm - anchor;
		p.slip = displacement - p.normal.dot(displacement) * p.normal;
		p.tangents.col(0) = Vector(s.mTangentsWorld[0]);
		p.tangents.col(1) = Vector(s.mTangentsWorld[1]);
		p.load = s.mStiffness * std::max(0.0, -(s.mStartGap + p.normal.dot(displacement)));
		p.cap = p.load * s.mFrictionCoefficient;
		materials.push_back(p);
	}
	return materials;
}
bool Sticks(unsigned mask, std::size_t i)
{
	return (mask & (1u << i)) != 0;
}
V Equations(const std::vector<ContactSample> &samples, const V &q, const V3 &push, unsigned mask, V3 &total, V3 &moment)
{
	V f = V::Zero(q.size());
	total.setZero();
	moment.setZero();
	Eigen::Index index = 6;
	for (std::size_t i = 0; const auto &p : Geometry(samples, q))
	{
		V3 force = p.load * p.normal;
		if (Sticks(mask, i))
		{
			force -= p.tangents * q.segment<2>(index);
			f.segment<2>(index) = Stiffness * p.tangents.transpose() * p.slip;
			index += 2;
		}
		else if (p.slip.norm() > 1e-15)
			force -= p.cap * p.slip.normalized();
		total += force;
		moment += p.arm.cross(force);
		++i;
	}
	f.head<3>() = Stiffness * q.head<3>() - push - total;
	const V3 rotation = q.segment<3>(3);
	f.segment<3>(3) = -moment;
	if (rotation.norm() > 0)
		f.segment<3>(3) += 20 * std::sin(rotation.norm()) * rotation.normalized();
	return f;
}
// Project the redundant stick forces onto the intersection of equilibrium's
// affine subspace and the Cartesian product of the individual force disks.
bool FeasibleForces(const std::vector<Material> &materials, unsigned mask, V &q)
{
	const Eigen::Index count = q.size() - 6;
	if (count == 0)
		return true;
	M					balance = M::Zero(6, count);
	std::vector<double> radii;
	Eigen::Index		col = 0;
	for (std::size_t i = 0; i < materials.size(); ++i)
		if (Sticks(mask, i))
		{
			const auto &p = materials[i];
			for (Eigen::Index j = 0; j < 2; ++j)
			{
				balance.block<3, 1>(0, col + j) = p.tangents.col(j);
				balance.block<3, 1>(3, col + j) = p.arm.cross(p.tangents.col(j));
			}
			radii.push_back(p.cap);
			col += 2;
		}
	const V	   target = balance * q.tail(count);
	const auto svd = balance.jacobiSvd<Eigen::ComputeThinU | Eigen::ComputeThinV>();
	V		   x = q.tail(count), pa = V::Zero(count), pd = pa;
	for (int iteration = 0; iteration < 500; ++iteration)
	{
		const V a = x + pa;
		const V y = a + svd.solve(target - balance * a);
		pa = a - y;
		const V b = y + pd;
		x = b;
		for (Eigen::Index j = 0; j < count; j += 2)
		{
			const double norm = x.segment<2>(j).norm(), cap = radii[static_cast<std::size_t>(j / 2)];
			if (norm > cap)
				x.segment<2>(j) *= cap / norm;
		}
		pd = b - x;
		if ((balance * x - target).norm() < 1e-9)
		{
			q.tail(count) = x;
			return true;
		}
	}
	return false;
}
std::optional<Reference> Oracle(const std::vector<ContactSample> &samples, Vec3 load)
{
	const unsigned all = (1u << samples.size()) - 1;
	// At equality prefer a zero-displacement solution. A failed mask supplies no oracle.
	std::vector<unsigned> masks{all, 0};
	for (unsigned mask = 1; mask < all; ++mask)
		masks.push_back(mask);
	for (const unsigned mask : masks)
	{
		Eigen::Index n = 6;
		for (std::size_t i = 0; i < samples.size(); ++i)
			if (Sticks(mask, i))
				n += 2;
		V q = V::Zero(n);
		if (mask != all)
			q[0] = 0.0001;
		V3		   total, moment;
		const auto eval = [&](const V &x)
		{ return Equations(samples, x, Vector(load), mask, total, moment); };
		for (int iteration = 0; iteration < 40; ++iteration)
		{
			const V f = eval(q);
			if (f.norm() < 1e-9)
			{
				const auto		materials = Geometry(samples, q);
				bool			valid = FeasibleForces(materials, mask, q);
				std::vector<V3> slips;
				for (std::size_t i = 0; i < materials.size(); ++i)
				{
					slips.push_back(materials[i].slip);
					valid = valid && (Sticks(mask, i) ? slips.back().norm() < 1e-9 : slips.back().norm() > 1e-9);
				}
				if (valid && eval(q).norm() < 1e-8)
					return Reference{q.head(6), total, moment, std::move(slips)};
				break;
			}
			M jac(n, n);
			for (Eigen::Index j = 0; j < n; ++j)
			{
				V dq = V::Zero(n);
				dq[j] = 1e-7;
				jac.col(j) = (eval(q + dq) - eval(q - dq)) / (2 * dq[j]);
			}
			auto svd = jac.jacobiSvd<Eigen::ComputeThinU | Eigen::ComputeThinV>();
			svd.setThreshold(1e-9);
			const V step = svd.solve(-f);
			double	alpha = 1;
			while (alpha > 1e-6 && eval(q + alpha * step).norm() >= f.norm())
				alpha *= 0.5;
			if (alpha <= 1e-6)
				break;
			q += alpha * step;
		}
	}
	return {};
}
TEST(ContactActiveSet, PivotAboutOneStickingPoint)
{
	const Transform pose({0, 0, -0.001}, {});
	auto			samples = Supports(2, pose);
	for (std::size_t i = 0; i < samples.size(); ++i)
	{
		auto &sample = samples[i];
		sample.mLocalAnchor = {0, i == 0 ? -0.1 : 0.1, 0};
		sample.mStartPointWorld = pose.TransformPoint(sample.mLocalAnchor);
		sample.mFrictionCoefficient = i == 0 ? 0.8 : 0.1;
	}
	const Vec3 load{3, 0, -10};
	const auto oracle = Oracle(samples, load);
	ASSERT_TRUE(oracle);
	const auto result = SolveContact(Step(pose, samples, load));
	ASSERT_TRUE(result.mSolution);
	const auto &solution = *result.mSolution;
	EXPECT_EQ(solution.mContacts[0].mState, ContactState::Sticking);
	EXPECT_EQ(solution.mContacts[1].mState, ContactState::Sliding);
	EXPECT_GT(std::abs(oracle->mPose[5]), 1e-5);
	EXPECT_LT((Vector(solution.mPose.GetPosition() - pose.GetPosition()) - oracle->mPose.head<3>()).norm(), 1e-9);
	EXPECT_LT((Vector(Log(ToMat3(solution.mPose.GetRotation()))) - oracle->mPose.tail<3>()).norm(), 1e-8);
	for (std::size_t i = 0; i < 2; ++i)
	{
		const auto &point = solution.mContacts[i];
		const V3	slip{point.mSlip[0], point.mSlip[1], 0};
		EXPECT_LT((slip - oracle->mSlips[i]).norm(), 1e-9);
		EXPECT_LT(point.mDiskExcess, 1e-7);
	}
}

class ActiveSetTest : public ::testing::TestWithParam<std::tuple<int, double, bool>>
{
};
TEST_P(ActiveSetTest, EquilibriumAndPerDiskFeasibility)
{
	const auto [count, ratio, uneven] = GetParam();
	const Transform pose({0, 0, -0.001}, {});
	auto			samples = Supports(static_cast<std::size_t>(count), pose);
	if (count == 3)
	{
		samples[0].mLocalAnchor = {-0.1, 0, 0};
		samples[1].mLocalAnchor = {0.05, -0.1, 0};
		samples[2].mLocalAnchor = {0.05, 0.1, 0};
		for (auto &s : samples)
			s.mStartPointWorld = pose.TransformPoint(s.mLocalAnchor);
	}
	if (uneven)
	{
		for (std::size_t i = 0; i < samples.size(); ++i)
		{
			samples[i].mStiffness = i < 2 ? 2000 : 3000;
			samples[i].mFrictionCoefficient = i < 2 ? 0.1 : 2.3 / 3;
		}
	}
	const Vec3 load{5 * ratio, 0, -10};
	const auto oracle = Oracle(samples, load);
	ASSERT_TRUE(oracle);
	double maxResidual = 0;
	for (double rho : {100., 1000., 10000.})
	{
		std::ranges::reverse(samples);
		for (auto &s : samples)
			s.mRho = rho;
		ContactSolveOptions o;
		o.mRecordTrace = true;
		const auto result = SolveContact(Step(pose, samples, load), o);
		ASSERT_TRUE(result.mSolution) << static_cast<int>(result.mStatus) << " rho=" << rho;
		const auto &solution = *result.mSolution;
		EXPECT_LT((Vector(solution.mPose.GetPosition() - pose.GetPosition()) - oracle->mPose.head<3>()).norm(), 1e-9);
		EXPECT_LT((Vector(Log(ToMat3(solution.mPose.GetRotation()))) - oracle->mPose.tail<3>()).norm(), 1e-8);
		V3 total = V3::Zero(), moment = V3::Zero();
		for (const auto &p : solution.mContacts)
		{
			const auto &s = *std::ranges::find(samples, p.mFeatureId, &ContactSample::mFeatureId);
			const auto	force = Vector(p.mTangentForceWorld + p.mNormalLoad * s.mNormalWorld);
			total += force;
			moment += Vector(solution.mPose.TransformDirection(s.mLocalAnchor)).cross(force);
			EXPECT_LE(p.mDiskExcess, 1e-7);
			EXPECT_LE(p.mProjectionResidual, 1e-7);
			const auto slip = Vector(s.mTangentsWorld[0] * p.mSlip[0] + s.mTangentsWorld[1] * p.mSlip[1]);
			EXPECT_LT((slip - oracle->mSlips[p.mFeatureId - 11]).norm(), 1e-9);
			EXPECT_EQ(p.mState, ratio <= 1 ? ContactState::Sticking : ContactState::Sliding);
		}
		EXPECT_LT((total - oracle->mForce).norm(), 1e-7);
		EXPECT_LT((moment - oracle->mTorque).norm(), 1e-7);
		if (count == 4)
		{
			ASSERT_FALSE(result.mDiagnostics.mTrace.empty());
			EXPECT_EQ(result.mDiagnostics.mTrace.front().mLinear.mDimension, 14u);
			EXPECT_EQ(result.mDiagnostics.mTrace.front().mLinear.mRank, 9u);
		}
		maxResidual = std::max(maxResidual, result.mDiagnostics.mScaledForceResidual);
	}
	RecordProperty("oracle_translation_m", std::format("{:.9g}", oracle->mPose[0]));
	RecordProperty("max_scaled_force_residual", std::format("{:.9g}", maxResidual));
}
INSTANTIATE_TEST_SUITE_P(Supports, ActiveSetTest, ::testing::Values(std::tuple{1, 0.8, false}, std::tuple{1, 1.0, false}, std::tuple{1, 1.2, false}, std::tuple{2, 0.8, false}, std::tuple{2, 1.0, false}, std::tuple{2, 1.2, false}, std::tuple{3, 0.8, false}, std::tuple{3, 1.2, false}, std::tuple{4, 0.8, false}, std::tuple{4, 1.0, false}, std::tuple{4, 1.2, false}, std::tuple{4, 0.8, true}, std::tuple{4, 1.0, true}, std::tuple{4, 1.2, true}));
} // namespace
