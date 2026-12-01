#pragma once

#include <HibikiPhysics/Math.h>

namespace HibikiPhysics
{
class FreeRigidPotential;

// Inertia and the mass second moment are about the center of mass, in kg m².
// Both conversions validate the dynamic rigid-body domain.
[[nodiscard]] Mat3 MassSecondMomentFromInertia(const Mat3 &inInertiaAboutComBody);
[[nodiscard]] Mat3 InertiaFromMassSecondMoment(const Mat3 &inMassSecondMoment);

class RigidBodyProperties
{
  public:
	RigidBodyProperties(double inMass, Vec3 inLocalCenterOfMass, const Mat3 &inInertiaAboutComBody);

	[[nodiscard]] double	  GetMass() const noexcept { return mMass; }
	[[nodiscard]] Vec3		  GetLocalCenterOfMass() const noexcept { return mLocalCenterOfMass; }
	[[nodiscard]] const Mat3 &GetInertiaAboutComBody() const noexcept { return mInertia; }
	[[nodiscard]] const Mat3 &GetMassSecondMoment() const noexcept { return mSecondMoment; }

  private:
	friend class FreeRigidPotential;

	double mMass;
	Vec3   mLocalCenterOfMass;
	Mat3   mInertia;
	Mat3   mSecondMoment;
	// mInertia / mInertiaScale = mInertiaLower * transpose(mInertiaLower).
	Mat3   mInertiaLower;
	double mInertiaScale;
};

// The translation is the world COM. Subtract R * local COM for the modeling origin.
class RigidBodyState
{
  public:
	[[nodiscard]] static RigidBodyState FromWorldKinematics(Transform inComPose, Vec3 inLinearVelocityWorld, Vec3 inAngularVelocityWorld);

	[[nodiscard]] Transform GetComPose() const noexcept { return mComPose; }
	[[nodiscard]] Vec3		GetLinearVelocityWorld() const noexcept { return mLinearVelocityWorld; }
	// The initial value is R^T * omegaWorld. Stepping stores the inverse Cayley velocity in the body frame.
	[[nodiscard]] Vec3 GetAngularVelocityBody() const noexcept { return mAngularVelocityBody; }
	[[nodiscard]] Vec3 GetAngularVelocityWorld() const noexcept { return mComPose.TransformDirection(mAngularVelocityBody); }

  private:
	friend class FreeRigidPotential;

	RigidBodyState(Transform inComPose, Vec3 inLinearVelocityWorld, Vec3 inAngularVelocityBody) noexcept;

	Transform mComPose;
	Vec3	  mLinearVelocityWorld;
	Vec3	  mAngularVelocityBody;
};

// SI world-frame loads for a single step. The force excludes gravity.
struct RigidStepLoads
{
	Vec3 mGravityWorld;
	Vec3 mForceWorld;
	Vec3 mTorqueWorldAboutCom;
};
} // namespace HibikiPhysics
