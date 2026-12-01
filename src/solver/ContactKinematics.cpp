#include "ContactSolverInternal.h"

namespace HibikiPhysics::ContactDetail
{
Disk Project(ContactPair y, double radius, double tieTolerance, bool exterior)
{
	Disk disk;
	if (radius == 0)
		return disk;
	const double length = Norm(y);
	const bool	 outside = length > radius;
	const bool	 tie = length > 0 && std::abs(length - radius) <= tieTolerance * std::max(length, radius);
	disk.mValue = y;
	if (outside)
		for (std::size_t i = 0; i < 2; ++i)
			disk.mValue[i] = radius * (y[i] / length);
	disk.mBranch = tie ? (exterior ? ContactBranch::BoundaryExterior : ContactBranch::BoundaryInterior) : (outside ? ContactBranch::Exterior : ContactBranch::Interior);
	disk.mDerivative = {{{1, 0}, {0, 1}}};
	if (Exterior(disk.mBranch))
	{
		const double	  scale = tie ? 1 : radius / length;
		const ContactPair perpendicular{-y[1] / length, y[0] / length};
		for (std::size_t i = 0; i < 2; ++i)
			for (std::size_t j = 0; j < 2; ++j)
				disk.mDerivative[i][j] = scale * perpendicular[i] * perpendicular[j];
	}
	return disk;
}
Kinematics EvaluatePoint(const Transform &start, const Transform &pose, const ContactSample &sample)
{
	const Vec3	 arm = pose.TransformDirection(sample.mLocalAnchor);
	const Vec3	 delta = (pose.GetPosition() - start.GetPosition()) + (arm - start.TransformDirection(sample.mLocalAnchor)) + (start.TransformPoint(sample.mLocalAnchor) - sample.mStartPointWorld);
	const double gap = sample.mStartGap + sample.mNormalWorld.Dot(delta);
	const double penetration = std::max(-gap, 0.0);
	const double load = sample.mStiffness * penetration;
	return {arm, gap, 0.5 * load * penetration, load, gap < 0 ? sample.mStiffness : 0, {sample.mTangentsWorld[0].Dot(delta), sample.mTangentsWorld[1].Dot(delta)}};
}
Row Jacobian(Vec3 arm, Vec3 axis)
{
	const auto torque = arm.Cross(axis);
	return {axis.mX, axis.mY, axis.mZ, torque.mX, torque.mY, torque.mZ};
}
Mat3 Curvature(Vec3 arm, Vec3 axis)
{
	const auto a = Mat3::FromColumns(arm, {}, {});
	const auto b = Mat3::FromColumns(axis, {}, {});
	return (a * b.Transpose() + b * a.Transpose()) * 0.5 - Mat3::Identity() * arm.Dot(axis);
}
std::optional<System> Assemble(const ContactStepInput &input, const ContactSolveOptions &options, const std::vector<FrozenPoint> &points, const Candidate &candidate)
{
	auto smooth = input.mSmoothPotential(candidate.mPose);
	if (!smooth)
		return {};
	const std::size_t n = 6 + 2 * points.size();
	System			  system{Matrix(n), Vector(n), {}, smooth->mEnergy};
	auto			 &a = system.mJacobian;
	auto			 &f = system.mResidual;
	const auto		  translation = smooth->mTranslationGradient;
	const auto		  rotation = smooth->mRotationGradient;
	const Row		  gradient{translation.mX, translation.mY, translation.mZ, rotation.mX, rotation.mY, rotation.mZ};
	std::ranges::copy(gradient, f.begin());
	for (std::size_t i = 0; i < 3; ++i)
		for (std::size_t j = 0; j < 3; ++j)
		{
			a(i, j) = smooth->mTranslationHessian(i, j);
			a(i, 3 + j) = a(3 + j, i) = smooth->mMixedHessian(i, j);
			a(3 + i, 3 + j) = smooth->mRotationHessian(i, j);
		}
	for (std::size_t k = 0; k < points.size(); ++k)
	{
		const auto	&point = points[k];
		const auto	&sample = point.mSample;
		const auto	 geometry = EvaluatePoint(input.mStartPose, candidate.mPose, sample);
		const auto	 lambda = candidate.mLambda[k];
		const auto	 slip = geometry.mSlip;
		const double radius = point.mLoad * sample.mFrictionCoefficient;
		if (!std::isfinite(radius) || !std::isfinite(geometry.mGap) || !Finite(slip))
			return {};
		Disk disk;
		if (radius > 0)
		{
			const ContactPair y{lambda[0] + sample.mRho * slip[0], lambda[1] + sample.mRho * slip[1]};
			if (!std::isfinite(Norm(y)))
				return {};
			disk = Project(y, radius, options.mBoundaryTolerance, Exterior(point.mBranch));
		}
		const std::size_t		 index = 6 + 2 * k;
		const auto				 normal = Jacobian(geometry.mArm, sample.mNormalWorld);
		const std::array<Row, 2> tangent{Jacobian(geometry.mArm, sample.mTangentsWorld[0]), Jacobian(geometry.mArm, sample.mTangentsWorld[1])};
		const Vec3				 resistance = sample.mTangentsWorld[0] * lambda[0] + sample.mTangentsWorld[1] * lambda[1];
		const auto				 curvature = Curvature(geometry.mArm, resistance - sample.mNormalWorld * geometry.mLoad);
		system.mEnergy += geometry.mEnergy;
		for (std::size_t i = 0; i < 6; ++i)
		{
			f[i] += tangent[0][i] * lambda[0] + tangent[1][i] * lambda[1] - normal[i] * geometry.mLoad;
			for (std::size_t j = 0; j < 6; ++j)
				a(i, j) += geometry.mCurvature * normal[i] * normal[j];
			for (std::size_t beta = 0; beta < 2; ++beta)
			{
				a(i, index + beta) = tangent[beta][i];
				a(index + beta, i) = -sample.mRho * (disk.mDerivative[beta][0] * tangent[0][i] + disk.mDerivative[beta][1] * tangent[1][i]);
			}
		}
		for (std::size_t i = 0; i < 3; ++i)
			for (std::size_t j = 0; j < 3; ++j)
				a(i + 3, j + 3) += curvature(i, j);
		for (std::size_t i = 0; i < 2; ++i)
		{
			f[index + i] = lambda[i] - disk.mValue[i];
			for (std::size_t j = 0; j < 2; ++j)
				a(index + i, index + j) = (i == j ? 1.0 : 0.0) - disk.mDerivative[i][j];
		}
		const double excess = std::max(0.0, Norm(lambda) - radius);
		ContactState state = ContactState::Undetermined;
		if (radius == 0)
		{
			if (Norm(lambda) <= options.mForceTolerance)
				state = point.mLoad == 0 ? ContactState::Separated : ContactState::Frictionless;
		}
		else if (excess <= options.mForceTolerance)
		{
			const double distance = Norm(slip);
			if (distance <= options.mSlipTolerance)
				state = ContactState::Sticking;
			else if (std::hypot(lambda[0] - radius * (slip[0] / distance), lambda[1] - radius * (slip[1] / distance)) <= options.mForceTolerance)
				state = ContactState::Sliding;
		}
		system.mPoints.push_back({sample.mFeatureId, geometry.mGap, point.mLoad, geometry.mLoad, radius, sample.mTangentsWorld, slip, lambda, -resistance, std::hypot(f[index], f[index + 1]), excess, state, disk.mBranch, point.mRetries});
	}
	if (!std::isfinite(system.mEnergy) || !Finite(f) || !Finite(a.mValues))
		return {};
	return system;
}
} // namespace HibikiPhysics::ContactDetail
