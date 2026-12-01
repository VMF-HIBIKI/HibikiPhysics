#include <HibikiPhysics/JointActuatorProtocol.h>
#include <cmath>
#include <memory>

namespace HibikiPhysics
{
namespace
{
bool IsNonnegative(double value) noexcept
{
	return std::isfinite(value) && value >= 0;
}

class NullJointActuatorProvider final : public JointActuatorProvider
{
	JointActuatorResult EvaluateValid(const JointActuatorDescriptor &, const JointActuatorInput &) const noexcept override { return {}; }
};
} // namespace

JointActuatorDiagnostic ValidateJointActuator(const JointActuatorDescriptor &inDescriptor, const JointActuatorInput &inInput) noexcept
{
	using enum JointActuatorDiagnostic;
	if (inDescriptor.mAxis != JointAxisKind::Rotary && inDescriptor.mAxis != JointAxisKind::Linear)
		return InvalidAxis;
	if (const auto &drive = inDescriptor.mDrive; drive && (!std::isfinite(drive->mTargetPosition) || !std::isfinite(drive->mTargetVelocity) || !IsNonnegative(drive->mStiffness) || !IsNonnegative(drive->mDamping)))
		return InvalidDrive;
	if (const auto &limit = inDescriptor.mLimit; limit && (!std::isfinite(limit->mLower) || !std::isfinite(limit->mUpper) || limit->mLower > limit->mUpper))
		return InvalidLimit;
	if (const auto &elastic = inDescriptor.mElastic; elastic && (!std::isfinite(elastic->mRestPosition) || !IsNonnegative(elastic->mStiffness) || !IsNonnegative(elastic->mDamping)))
		return InvalidElastic;
	if (const auto &friction = inDescriptor.mDryFriction; friction && (!IsNonnegative(friction->mStaticEffort) || !IsNonnegative(friction->mKineticEffort) || friction->mKineticEffort > friction->mStaticEffort))
		return InvalidDryFriction;
	if (!std::isfinite(inInput.mPosition) || !std::isfinite(inInput.mVelocity))
		return InvalidState;
	if (!std::isfinite(inInput.mTimeStep) || inInput.mTimeStep <= 0)
		return InvalidTimeStep;
	return Ok;
}

JointActuatorResult JointActuatorProvider::Evaluate(const JointActuatorDescriptor &inDescriptor, const JointActuatorInput &inInput) const noexcept
{
	const auto diagnostic = ValidateJointActuator(inDescriptor, inInput);
	if (diagnostic != JointActuatorDiagnostic::Ok)
		return {0, diagnostic};
	return EvaluateValid(inDescriptor, inInput);
}

const CapabilitySlot<JointActuatorProvider> &JointActuatorSlot()
{
	static const CapabilitySlot<JointActuatorProvider> slot("hibiki.joint_actuator");
	return slot;
}

CapabilityRegistration NullJointActuatorPlugin()
{
	return JointActuatorSlot().Factory("hibiki.joint_actuator.null", []
									   { return std::make_unique<NullJointActuatorProvider>(); });
}
} // namespace HibikiPhysics
