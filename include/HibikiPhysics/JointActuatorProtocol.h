#pragma once

#include <HibikiPhysics/Plugin.h>
#include <cstdint>
#include <optional>

namespace HibikiPhysics
{
// Coordinates are radians or metres along the host's positive joint axis.
enum class JointAxisKind : std::uint8_t
{
	Rotary = 0,
	Linear = 1
};
enum class JointActuatorDiagnostic : std::uint8_t
{
	Ok = 0,
	Placeholder = 1,
	InvalidAxis = 2,
	InvalidDrive = 3,
	InvalidLimit = 4,
	InvalidElastic = 5,
	InvalidDryFriction = 6,
	InvalidState = 7,
	InvalidTimeStep = 8
};

struct JointDriveParameters
{
	double mTargetPosition = 0;
	double mTargetVelocity = 0;
	double mStiffness = 0;
	double mDamping = 0;
};

struct JointLimitParameters
{
	double mLower = 0;
	double mUpper = 0;
};

struct JointElasticParameters
{
	double mRestPosition = 0;
	double mStiffness = 0;
	double mDamping = 0;
};

struct JointDryFrictionParameters
{
	double mStaticEffort = 0;
	double mKineticEffort = 0;
};

struct JointActuatorDescriptor
{
	JointAxisKind							  mAxis = JointAxisKind::Rotary;
	std::optional<JointDriveParameters>		  mDrive;
	std::optional<JointLimitParameters>		  mLimit;
	std::optional<JointElasticParameters>	  mElastic;
	std::optional<JointDryFrictionParameters> mDryFriction;
};

struct JointActuatorInput
{
	double mPosition = 0;
	double mVelocity = 0;
	double mTimeStep = 0; // Supply a positive duration in seconds.
};

struct JointActuatorResult
{
	double					mEffort = 0; // Torque in N m for rotary axes, force in N for linear axes.
	JointActuatorDiagnostic mDiagnostic = JointActuatorDiagnostic::Placeholder;
};

[[nodiscard]] JointActuatorDiagnostic ValidateJointActuator(const JointActuatorDescriptor &inDescriptor, const JointActuatorInput &inInput) noexcept;

class JointActuatorProvider
{
  public:
	virtual ~JointActuatorProvider() = default;
	[[nodiscard]] JointActuatorResult Evaluate(const JointActuatorDescriptor &inDescriptor, const JointActuatorInput &inInput) const noexcept;

  private:
	virtual JointActuatorResult EvaluateValid(const JointActuatorDescriptor &inDescriptor, const JointActuatorInput &inInput) const noexcept = 0;
};

[[nodiscard]] const CapabilitySlot<JointActuatorProvider> &JointActuatorSlot();
[[nodiscard]] CapabilityRegistration					   NullJointActuatorPlugin();
} // namespace HibikiPhysics
