#pragma once

#include <HibikiPhysics/Math.h>
#include <HibikiPhysics/Plugin.h>
#include <cstddef>
#include <cstdint>

namespace HibikiPhysics
{
// Caller-owned instance ID (zero is valid). mStart maps local to world at t=0.
// The origin moves by t times the full-step world linear displacement.
// Left-apply the world axis-angle rotation t * mAngularDisplacement (radians).
struct MotionSweep
{
	std::size_t mId{};
	Transform	mStart{};
	Vec3		mLinearDisplacement{};
	Vec3		mAngularDisplacement{};
};

// Distinct instances, over a closed interval in normalized whole-step time.
struct TimeOfImpactQuery
{
	MotionSweep mA{}, mB{};
	double		mBegin = 0.0;
	double		mEnd = 1.0;
};

enum class TimeOfImpactStatus : std::uint8_t
{
	Miss = 0,
	Hit = 1
};

// Hit reports earliest contact (mBegin for initial overlap). Miss reports mEnd.
struct TimeOfImpactResult
{
	TimeOfImpactStatus mStatus = TimeOfImpactStatus::Miss;
	double			   mTime = 1.0;
};

class ContinuousCollisionProvider
{
  public:
	virtual ~ContinuousCollisionProvider() = default;
	// Synchronously borrows inQuery. Invalid input throws invalid_argument before
	// dispatch. Invalid provider output throws logic_error.
	[[nodiscard]] TimeOfImpactResult Query(const TimeOfImpactQuery &inQuery) const;

  private:
	[[nodiscard]] virtual TimeOfImpactResult DoQuery(const TimeOfImpactQuery &inQuery) const = 0;
};

[[nodiscard]] const CapabilitySlot<ContinuousCollisionProvider> &ContinuousCollisionSlot();
// Wiring placeholder: reports Miss even for overlapping shapes. Its result
// cannot establish that advancing either object is safe.
[[nodiscard]] CapabilityRegistration NoHitContinuousCollisionPlugin();
} // namespace HibikiPhysics
