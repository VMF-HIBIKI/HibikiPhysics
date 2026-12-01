#pragma once

#include <HibikiPhysics/Plugin.h>
#include <array>
#include <cstdint>
#include <variant>
#include <vector>

namespace HibikiPhysics
{
// Host-assigned identifier. Zero is reserved.
struct SensorId
{
	explicit constexpr SensorId(std::uint64_t inValue) : mValue(inValue) {}
	std::uint64_t mValue;
};

struct SensorSampleContext
{
	std::uint64_t mStep{};
	double		  mTimeSeconds{};
};

struct ImuSpec
{
};
struct ContactForceSpec
{
};
struct DepthSpec
{
	std::uint32_t mWidth{};
	std::uint32_t mHeight{};
};

struct SensorRequest
{
	SensorId										   mSensor{0};
	SensorSampleContext								   mContext{};
	std::variant<ImuSpec, ContactForceSpec, DepthSpec> mSpecification{};
};

// Local sensor frame, XYZ. Specific force in m/s^2 (zero in free fall), angular velocity in rad/s.
struct ImuSample
{
	std::array<double, 3> mSpecificForce{};
	std::array<double, 3> mAngularVelocity{};
};

// Net contact force on the measured object in newtons, in local sensor XYZ coordinates.
struct ContactForceSample
{
	std::array<double, 3> mForce{};
};

// Optical-axis depths in meters, row-major from top left. Positive infinity indicates a miss.
struct DepthSample
{
	std::uint32_t	   mWidth{};
	std::uint32_t	   mHeight{};
	std::vector<float> mDepthMeters;
};

enum class SensorDiagnosticCode : std::uint8_t
{
	NoSample = 1,
	InvalidInput = 2,
	InvalidOutput = 3
};
enum class SensorField : std::uint8_t
{
	None,
	Sensor,
	Time,
	Width,
	Height,
	ElementCount,
	Payload
};

struct SensorDiagnostic
{
	SensorDiagnosticCode mCode;
	SensorField			 mField;
};

using SensorPayload = std::variant<ImuSample, ContactForceSample, DepthSample, SensorDiagnostic>;
struct SensorResult
{
	SensorId			mSensor;
	SensorSampleContext mContext;
	SensorPayload		mPayload;
};

// Calls on the same provider are serialized by the host. Results own all sample data.
class SensorProvider
{
  public:
	virtual ~SensorProvider() = default;
	[[nodiscard]] SensorResult Sample(const SensorRequest &inRequest);

  protected:
	virtual SensorPayload DoSample(const SensorRequest &inRequest) = 0;
};

const CapabilitySlot<SensorProvider> &SensorSlot();
CapabilityRegistration				  ReferenceSensorPlugin();
} // namespace HibikiPhysics
