#include <HibikiPhysics/FreeRigidStep.h>
#include "../math/SmallLinearAlgebra.h"
#include <stdexcept>

namespace HibikiPhysics
{
namespace
{
using namespace Detail;

Mat3 RotationDifference(const Quat &inRotation) noexcept
{
	const auto [w, x, y, z] = inRotation.ToWXYZ();
	const Mat3 cross = Skew({x, y, z});
	return (2 * w) * cross + 2 * (cross * cross);
}

double InnerProduct(const Mat3 &inLeft, const Mat3 &inRight) noexcept
{
	double result = 0;
	for (std::size_t i = 0; i < inLeft.mElements.size(); ++i)
		result += inLeft.mElements[i] * inRight.mElements[i];
	return result;
}

double LowerInertiaBound(const Mat3 &inInertia, const Mat3 &inLower) noexcept
{
	// Bound the infinity norm of the inverse triangular factor by row sums,
	// then account for the difference between L L^T and the stored inertia.
	const double row0 = 1 / inLower(0, 0);
	const double row1 = (1 + std::abs(inLower(1, 0)) * row0) / inLower(1, 1);
	const double row2 = (1 + std::abs(inLower(2, 0)) * row0 + std::abs(inLower(2, 1)) * row1) / inLower(2, 2);
	const double inverse = 1 / std::max({row0, row1, row2});
	const double factorError = InfinityNorm(inInertia - inLower * inLower.Transpose()) + 8 * Epsilon * InfinityNorm(inInertia);
	return inverse * inverse / 3 - factorError;
}

std::optional<Vec3> PredictAngularVelocity(const Mat3 &inInertia, const Mat3 &inLower, Vec3 inVelocity, double inStepSize)
{
	const double speed = InfinityNorm(inVelocity);
	if (speed == 0)
		return inVelocity;
	int speedExponent = 0;
	std::frexp(speed, &speedExponent);
	const double speedScale = std::scalbn(1., speedExponent - 1);
	const Vec3	 scaledVelocity = Divide(inVelocity, speedScale);
	const Vec3	 momentum = inInertia * scaledVelocity;
	const Vec3	 gyroscopic = momentum.Cross(scaledVelocity);
	// Solve for the velocity increment so an exact principal-axis spin never
	// passes through a poorly conditioned solve for its absolute velocity.
	if (InfinityNorm(gyroscopic) == 0)
		return inVelocity;

	const double minimumInertia = LowerInertiaBound(inInertia, inLower);
	if (!(minimumInertia > 0))
		return std::nullopt;
	const double stepSpin = inStepSize * speedScale;
	const Vec3	 stepMomentum = stepSpin * momentum;
	const Vec3	 rhs = stepSpin * gyroscopic;
	if (!IsFinite(stepMomentum) || !IsFinite(rhs))
		return std::nullopt;

	const Mat3 left = SolveLower(inLower, Skew(stepMomentum));
	const Mat3 whitened = SolveLower(inLower, left.Transpose()).Transpose();
	const Vec3 k = SkewVector(whitened);
	const Vec3 c = SolveLower(inLower, rhs);
	if (!IsFinite(k) || !IsFinite(c))
		return std::nullopt;

	// Invert (1 - [k]) in the frame whitened by the Cholesky factor.
	const double scale = std::max(1., InfinityNorm(k));
	const double inv = 1 / scale;
	const Vec3	 axis = Divide(k, scale);
	const Vec3	 y = (inv * inv) * c + inv * axis.Cross(c) + axis.Dot(c) * axis;
	const Vec3	 delta = SolveLowerTranspose(inLower, Divide(y, inv * inv + axis.Dot(axis)));
	const Vec3	 scaledResult = scaledVelocity + delta;
	const Vec3	 velocity = inVelocity + speedScale * delta;
	if (!IsFinite(velocity) || !IsFinite(delta))
		return std::nullopt;

	// The symmetric inertia provides a lower singular-value bound for
	// I - [h b]. Check the original equation, allowing for roundoff in its
	// products and sums, and bound the error relative to the predicted spin.
	const Vec3	 residual = rhs - (inInertia * delta - stepMomentum.Cross(delta));
	const double uNorm = InfinityNorm(scaledVelocity);
	const double deltaNorm = InfinityNorm(delta);
	const double equationScale = InfinityNorm(inInertia) * (deltaNorm + std::abs(stepSpin) * uNorm * (uNorm + deltaNorm));
	const double errorBound = residual.Length() + 32 * Epsilon * equationScale;
	if (!(errorBound <= std::sqrt(Epsilon) * minimumInertia * InfinityNorm(scaledResult)))
		return std::nullopt;
	return velocity;
}

double DivideByStepSquared(double inValue, double inStepFraction, int inStepExponent) noexcept
{
	int			 exponent = 0;
	const double fraction = std::frexp(inValue, &exponent);
	// Only the final coefficient is rounded at the physical scale.
	return std::scalbn((fraction / inStepFraction) / inStepFraction, exponent - 2 * inStepExponent);
}

Mat3 DivideByStepSquared(Mat3 inMatrix, double inStepFraction, int inStepExponent) noexcept
{
	for (double &value : inMatrix.mElements)
		value = DivideByStepSquared(value, inStepFraction, inStepExponent);
	return inMatrix;
}
} // namespace

RigidPrepareResult FreeRigidPotential::Prepare(const RigidBodyProperties &inProperties, const RigidBodyState &inState, RigidStepLoads inLoads, double inStepSize)
{
	if (!std::isfinite(inStepSize) || inStepSize <= 0)
		throw std::invalid_argument("Expected a finite positive step size");
	if (!IsFinite(inLoads.mGravityWorld) || !IsFinite(inLoads.mForceWorld) || !IsFinite(inLoads.mTorqueWorldAboutCom))
		throw std::invalid_argument("Expected finite world loads");

	const RigidPrepareResult failure{RigidStepStatus::NumericalFailure, std::nullopt};
	int						 stepExponent = 0;
	const double			 stepFraction = std::frexp(inStepSize, &stepExponent);

	FreeRigidPotential potential(inState, inStepSize);
	potential.mTranslationScale = DivideByStepSquared(inProperties.mMass, stepFraction, stepExponent);
	const Mat3	 weightedInertia = DivideByStepSquared(inProperties.mInertia, stepFraction, stepExponent);
	const double inertiaScale = InfinityNorm(weightedInertia);
	potential.mRotationScale = std::max(inertiaScale, inLoads.mTorqueWorldAboutCom.Length());
	const Vec3 acceleration = inLoads.mGravityWorld + Divide(inLoads.mForceWorld, inProperties.mMass);
	const Vec3 predictedVelocity = inState.GetLinearVelocityWorld() + inStepSize * acceleration;
	potential.mPredictedDisplacement = inStepSize * predictedVelocity;
	if (!IsFinite(weightedInertia) || !std::isfinite(potential.mRotationScale) || inertiaScale == 0 ||
		!std::isfinite(potential.mTranslationScale) || potential.mTranslationScale == 0 ||
		!IsFinite(potential.mPredictedDisplacement) || !IsFinite(inState.GetComPose().GetPosition() + potential.mPredictedDisplacement))
		return failure;
	const Mat3 inertia = Divide(inProperties.mInertia, inProperties.mInertiaScale);
	const auto velocity = PredictAngularVelocity(inertia, inProperties.mInertiaLower, inState.GetAngularVelocityBody(), inStepSize);
	if (!velocity)
		return failure;
	const Vec3 half = (0.5 * inStepSize) * *velocity;
	if (!IsFinite(half))
		return failure;

	const Quat start = inState.GetComPose().GetRotation();
	potential.mPredictedRelativeBody = Quat::FromWXYZ({1, half.mX, half.mY, half.mZ});
	const auto [w, x, y, z] = potential.mPredictedRelativeBody.ToWXYZ();
	const Vec3 worldVector = start.Rotate({x, y, z});
	const Quat predictedRelativeWorld = Quat::FromWXYZ({w, worldVector.mX, worldVector.mY, worldVector.mZ});
	const Mat3 predicted = ToMat3(start * potential.mPredictedRelativeBody);
	potential.mPredictedRelativeWorld = ToMat3(predictedRelativeWorld);
	const Mat3 weightedSecondMoment = DivideByStepSquared(inProperties.mSecondMoment, stepFraction, stepExponent);
	potential.mWeightedSecondMoment = SymmetricPart(predicted * weightedSecondMoment * predicted.Transpose());
	potential.mTorqueWorld = inLoads.mTorqueWorldAboutCom;
	const Mat3	 stiffness = TraceComplement(potential.mWeightedSecondMoment);
	const double stiffnessScale = MaxAbs(stiffness);
	if (!IsFinite(stiffness) || stiffnessScale == 0 || !Cholesky(Divide(stiffness, stiffnessScale)))
		return failure;
	return {RigidStepStatus::Converged, potential};
}

std::optional<RigidPotentialEvaluation> FreeRigidPotential::Evaluate(const RigidTrial &inTrial) const
{
	const Vec3 e = inTrial.mPositionOffsetWorld;
	if (!IsFinite(e))
		throw std::invalid_argument("Expected a finite trial displacement");

	const Mat3	 offset = RotationDifference(inTrial.mRotationOffsetWorld);
	const Mat3	 orientation = Mat3::Identity() + offset;
	const Mat3	 relative = orientation * mPredictedRelativeWorld;
	const Mat3	 weightedOffset = offset * mWeightedSecondMoment;
	const Mat3	 torque = relative * Skew(-0.5 * mTorqueWorld);
	const Mat3	 c = mWeightedSecondMoment + weightedOffset + torque;
	const Vec3	 translationGradient = mTranslationScale * e;
	const Vec3	 rotationGradient = 2 * SkewVector(weightedOffset + torque);
	const Mat3	 rotationHessian = TraceComplement(c);
	const double energy = (0.5 * e).Dot(translationGradient) + InnerProduct(0.5 * offset, weightedOffset) - mTorqueWorld.Dot(SkewVector(relative));
	if (!std::isfinite(energy) || !IsFinite(translationGradient) || !IsFinite(rotationGradient) || !IsFinite(rotationHessian))
		return std::nullopt;
	return RigidPotentialEvaluation{energy, translationGradient, rotationGradient, Mat3::Diagonal({mTranslationScale, mTranslationScale, mTranslationScale}), {}, rotationHessian};
}

std::optional<RigidTrial> FreeRigidPotential::Retract(const RigidTrial &inTrial, Vec3 inTranslation, Vec3 inRotationVector) const
{
	Quat increment;
	return RetractWithIncrement(inTrial, inTranslation, inRotationVector, increment);
}

std::optional<RigidTrial> FreeRigidPotential::RetractWithIncrement(const RigidTrial &inTrial, Vec3 inTranslation, Vec3 inRotationVector, Quat &outIncrement) const
{
	if (!IsFinite(inTrial.mPositionOffsetWorld) || !IsFinite(inTranslation) || !IsFinite(inRotationVector))
		throw std::invalid_argument("Expected finite trial displacement and local increments");
	const Vec3	 displacement = inTrial.mPositionOffsetWorld + inTranslation;
	const double angle = inRotationVector.Length();
	if (!IsFinite(displacement) || !std::isfinite(angle))
		return std::nullopt;

	Vec3 vector;
	if (angle <= 1e-4)
	{
		const double t2 = angle * angle;
		vector = (0.5 - t2 / 48 + t2 * t2 / 3840) * inRotationVector;
	}
	else
	{
		vector = std::sin(0.5 * angle) * Divide(inRotationVector, angle);
	}
	outIncrement = Quat::FromWXYZ({std::cos(0.5 * angle), vector.mX, vector.mY, vector.mZ});
	// An identity update leaves the stored trial untouched, including its sign.
	const Quat orientation = angle == 0 ? inTrial.mRotationOffsetWorld : outIncrement * inTrial.mRotationOffsetWorld;
	return RigidTrial{displacement, orientation};
}

double FreeRigidPotential::EnergyChange(const RigidTrial &inBefore, const RigidTrial &inAfter, const Quat &inIncrement) const noexcept
{
	const Vec3 deltaX = inAfter.mPositionOffsetWorld - inBefore.mPositionOffsetWorld;
	const Mat3 offset = RotationDifference(inBefore.mRotationOffsetWorld);
	const Mat3 delta = RotationDifference(inIncrement) * (Mat3::Identity() + offset);
	// Use the quadratic energy difference directly so near-converged steps can
	// still be tested against Armijo when the two full objective values round alike.
	return (mTranslationScale * deltaX).Dot(inBefore.mPositionOffsetWorld + 0.5 * deltaX) +
		   InnerProduct(delta, (offset + 0.5 * delta) * mWeightedSecondMoment) -
		   mTorqueWorld.Dot(SkewVector(delta * mPredictedRelativeWorld));
}

Quat FreeRigidPotential::RelativeToStart(const RigidTrial &inTrial) const
{
	const auto [w, x, y, z] = inTrial.mRotationOffsetWorld.ToWXYZ();
	if (w == 1 && x == 0 && y == 0 && z == 0)
		return mPredictedRelativeBody;
	const Vec3 vector = mState.GetComPose().GetRotation().Inverse().Rotate({x, y, z});
	return Quat::FromWXYZ({w, vector.mX, vector.mY, vector.mZ}) * mPredictedRelativeBody;
}

std::optional<RigidBodyState> FreeRigidPotential::Reconstruct(const RigidTrial &inTrial, const Quat &inRelative) const
{
	const Vec3 displacement = mPredictedDisplacement + inTrial.mPositionOffsetWorld;
	const Vec3 position = mState.GetComPose().GetPosition() + displacement;
	const Vec3 linear = Divide(displacement, mStepSize);
	const auto [s, x, y, z] = inRelative.ToWXYZ();
	const Vec3 angular = Divide((2 / s) * Vec3{x, y, z}, mStepSize);
	const Quat orientation = mState.GetComPose().GetRotation() * inRelative;
	if (!IsFinite(position) || !IsFinite(linear) || !IsFinite(angular) || !IsFinite(orientation.Rotate(angular)))
		return std::nullopt;
	return RigidBodyState({position, orientation}, linear, angular);
}
} // namespace HibikiPhysics
