#include <HibikiPhysics/SensorProtocol.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>

namespace HibikiPhysics
{
namespace
{
SensorField ValidateInput(const SensorRequest &inRequest)
{
	if (!inRequest.mSensor.mValue)
		return SensorField::Sensor;
	const double time = inRequest.mContext.mTimeSeconds;
	if (!std::isfinite(time) || time < 0)
		return SensorField::Time;
	if (const auto *depth = std::get_if<DepthSpec>(&inRequest.mSpecification))
	{
		if (!depth->mWidth)
			return SensorField::Width;
		if (!depth->mHeight)
			return SensorField::Height;
		if (depth->mWidth > std::vector<float>().max_size() / depth->mHeight)
			return SensorField::ElementCount;
	}
	return SensorField::None;
}

bool Finite(const std::array<double, 3> &inVector)
{
	return std::ranges::all_of(inVector, [](double value)
							   { return std::isfinite(value); });
}

bool ValidDiagnostic(const SensorDiagnostic &inDiagnostic)
{
	switch (inDiagnostic.mField)
	{
	case SensorField::None:
		return inDiagnostic.mCode == SensorDiagnosticCode::NoSample;
	case SensorField::Sensor:
	case SensorField::Time:
		return inDiagnostic.mCode == SensorDiagnosticCode::InvalidInput;
	case SensorField::Width:
	case SensorField::Height:
	case SensorField::ElementCount:
		return inDiagnostic.mCode == SensorDiagnosticCode::InvalidInput || inDiagnostic.mCode == SensorDiagnosticCode::InvalidOutput;
	case SensorField::Payload:
		return inDiagnostic.mCode == SensorDiagnosticCode::InvalidOutput;
	}
	return false;
}

SensorField ValidateOutput(const SensorRequest &inRequest, const SensorPayload &inPayload)
{
	if (const auto *diagnostic = std::get_if<SensorDiagnostic>(&inPayload))
		return ValidDiagnostic(*diagnostic) ? SensorField::None : SensorField::Payload;
	if (const auto *imu = std::get_if<ImuSample>(&inPayload))
		return std::holds_alternative<ImuSpec>(inRequest.mSpecification) && Finite(imu->mSpecificForce) && Finite(imu->mAngularVelocity) ? SensorField::None : SensorField::Payload;
	if (const auto *force = std::get_if<ContactForceSample>(&inPayload))
		return std::holds_alternative<ContactForceSpec>(inRequest.mSpecification) && Finite(force->mForce) ? SensorField::None : SensorField::Payload;

	const auto *spec = std::get_if<DepthSpec>(&inRequest.mSpecification);
	const auto *depth = std::get_if<DepthSample>(&inPayload);
	if (!spec || !depth)
		return SensorField::Payload;
	if (depth->mWidth != spec->mWidth)
		return SensorField::Width;
	if (depth->mHeight != spec->mHeight)
		return SensorField::Height;
	if (depth->mDepthMeters.size() != static_cast<std::size_t>(spec->mWidth) * spec->mHeight)
		return SensorField::ElementCount;
	return std::ranges::all_of(depth->mDepthMeters, [](float value)
							   { return value > 0; })
			   ? SensorField::None
			   : SensorField::Payload;
}

class ReferenceSensor final : public SensorProvider
{
	SensorPayload DoSample(const SensorRequest &) override
	{
		return SensorDiagnostic{SensorDiagnosticCode::NoSample, SensorField::None};
	}
};
} // namespace

SensorResult SensorProvider::Sample(const SensorRequest &inRequest)
{
	if (const auto field = ValidateInput(inRequest); field != SensorField::None)
		return {inRequest.mSensor, inRequest.mContext, SensorDiagnostic{SensorDiagnosticCode::InvalidInput, field}};
	auto payload = DoSample(inRequest);
	if (const auto field = ValidateOutput(inRequest, payload); field != SensorField::None)
		payload = SensorDiagnostic{SensorDiagnosticCode::InvalidOutput, field};
	return {inRequest.mSensor, inRequest.mContext, std::move(payload)};
}

const CapabilitySlot<SensorProvider> &SensorSlot()
{
	static const CapabilitySlot<SensorProvider> slot("hibiki.sensor");
	return slot;
}

CapabilityRegistration ReferenceSensorPlugin()
{
	return SensorSlot().Factory("hibiki.reference_sensor", []
								{ return std::make_unique<ReferenceSensor>(); });
}
} // namespace HibikiPhysics
