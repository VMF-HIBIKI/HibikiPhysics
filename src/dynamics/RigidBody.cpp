#include <HibikiPhysics/RigidBody.h>
#include "../math/SmallLinearAlgebra.h"
#include <stdexcept>

namespace HibikiPhysics
{
namespace
{
using namespace Detail;

struct InertiaData
{
	Mat3   mInertia;
	Mat3   mSecondMoment;
	Mat3   mLower;
	double mScale;
};

Mat3 ToSecondMoment(const Mat3 &inInertia)
{
	Mat3 moment = -1 * inInertia;
	for (std::size_t i = 0; i < 3; ++i)
	{
		const auto [low, high] = std::minmax({inInertia((i + 1) % 3, (i + 1) % 3), inInertia((i + 2) % 3, (i + 2) % 3)});
		// Cancel comparable principal terms before adding a much smaller one.
		moment(i, i) = 0.5 * ((high - inInertia(i, i)) + low);
	}
	return moment;
}

InertiaData ValidateInertia(const Mat3 &inTensor, bool inIsInertia)
{
	// The tolerances are dimensionless. Symmetry is relative to the input scale
	// and small negative J eigenvalues are relative to the common inertia scale.
	constexpr double tolerance = 64 * Epsilon;
	if (!IsFinite(inTensor))
		throw std::invalid_argument("Expected a finite inertia tensor or mass second moment");
	const double inputScale = MaxAbs(inTensor);
	if (inputScale == 0)
		throw std::invalid_argument("A dynamic body requires positive definite inertia");
	const Mat3 scaled = Divide(inTensor, inputScale);
	if (MaxAbs(scaled - scaled.Transpose()) > tolerance)
		throw std::invalid_argument("Expected a symmetric inertia tensor or mass second moment");

	const Mat3 symmetric = SymmetricPart(scaled);
	Mat3	   inertia = inIsInertia ? symmetric : TraceComplement(symmetric);
	Mat3	   moment = inIsInertia ? ToSecondMoment(symmetric) : symmetric;
	if (!Cholesky(inertia))
		throw std::invalid_argument("A dynamic body requires positive definite inertia");
	const auto eigen = DiagonalizeSymmetric(moment);
	if (!eigen || std::ranges::min(eigen->mValues) < -tolerance * MaxAbs(inertia))
		throw std::invalid_argument("A mass second moment must be positive semidefinite");
	if (std::ranges::min(eigen->mValues) < 0)
	{
		const auto [x, y, z] = eigen->mValues;
		moment = SymmetricPart(eigen->mVectors * Mat3::Diagonal({std::max(0., x), std::max(0., y), std::max(0., z)}) * eigen->mVectors.Transpose());
		inertia = TraceComplement(moment);
	}

	const Mat3 physicalInertia = inputScale * inertia;
	const Mat3 physicalMoment = inputScale * moment;
	if (!IsFinite(physicalInertia) || !IsFinite(physicalMoment))
		throw std::invalid_argument("Inertia or mass second moment is outside the representable range");
	// Re-factor the stored inertia so the predictor solves with exactly the published tensor.
	const double inertiaScale = MaxAbs(physicalInertia);
	if (inertiaScale == 0)
		throw std::invalid_argument("The represented inertia must be nonzero");
	const Mat3 scaledInertia = Divide(physicalInertia, inertiaScale);
	const Mat3 scaledMoment = Divide(physicalMoment, inertiaScale);
	const auto lower = Cholesky(scaledInertia);
	const Mat3 inertiaFromMoment = TraceComplement(scaledMoment);
	if (!lower || !Cholesky(inertiaFromMoment) || MaxAbs(inertiaFromMoment - scaledInertia) > tolerance)
		throw std::invalid_argument("The represented tensor must define a dynamic body");
	return {physicalInertia, physicalMoment, *lower, inertiaScale};
}
} // namespace

Mat3 MassSecondMomentFromInertia(const Mat3 &inInertiaAboutComBody)
{
	return ValidateInertia(inInertiaAboutComBody, true).mSecondMoment;
}

Mat3 InertiaFromMassSecondMoment(const Mat3 &inMassSecondMoment)
{
	return ValidateInertia(inMassSecondMoment, false).mInertia;
}

RigidBodyProperties::RigidBodyProperties(double inMass, Vec3 inLocalCenterOfMass, const Mat3 &inInertiaAboutComBody)
	: mMass(inMass), mLocalCenterOfMass(inLocalCenterOfMass)
{
	if (!std::isfinite(inMass) || inMass <= 0 || !IsFinite(inLocalCenterOfMass))
		throw std::invalid_argument("Expected positive finite mass and a finite local center of mass");
	const auto data = ValidateInertia(inInertiaAboutComBody, true);
	mInertia = data.mInertia;
	mSecondMoment = data.mSecondMoment;
	mInertiaLower = data.mLower;
	mInertiaScale = data.mScale;
}

RigidBodyState::RigidBodyState(Transform inComPose, Vec3 inLinearVelocityWorld, Vec3 inAngularVelocityBody) noexcept
	: mComPose(inComPose), mLinearVelocityWorld(inLinearVelocityWorld), mAngularVelocityBody(inAngularVelocityBody)
{
}

RigidBodyState RigidBodyState::FromWorldKinematics(Transform inComPose, Vec3 inLinearVelocityWorld, Vec3 inAngularVelocityWorld)
{
	if (!IsFinite(inLinearVelocityWorld) || !IsFinite(inAngularVelocityWorld))
		throw std::invalid_argument("Expected finite world velocities");
	const Vec3 body = inComPose.GetRotation().Inverse().Rotate(inAngularVelocityWorld);
	if (!IsFinite(body) || !IsFinite(inComPose.TransformDirection(body)))
		throw std::invalid_argument("Angular velocity is outside the representable range");
	return {inComPose, inLinearVelocityWorld, body};
}
} // namespace HibikiPhysics
