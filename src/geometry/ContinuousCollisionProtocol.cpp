#include <HibikiPhysics/ContinuousCollisionProtocol.h>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace HibikiPhysics
{
namespace
{
bool IsFinite(Vec3 inVector)
{
	return std::isfinite(inVector.mX) && std::isfinite(inVector.mY) && std::isfinite(inVector.mZ);
}

class NoHitProvider final : public ContinuousCollisionProvider
{
	TimeOfImpactResult DoQuery(const TimeOfImpactQuery &inQuery) const override
	{
		return {TimeOfImpactStatus::Miss, inQuery.mEnd};
	}
};
} // namespace

TimeOfImpactResult ContinuousCollisionProvider::Query(const TimeOfImpactQuery &inQuery) const
{
	if (inQuery.mA.mId == inQuery.mB.mId)
		throw std::invalid_argument("Time of impact requires distinct instance IDs");
	for (const auto *sweep : {&inQuery.mA, &inQuery.mB})
		if (!IsFinite(sweep->mLinearDisplacement) || !IsFinite(sweep->mAngularDisplacement))
			throw std::invalid_argument("Sweep displacement must be finite");
	if (!(0 <= inQuery.mBegin && inQuery.mBegin <= inQuery.mEnd && inQuery.mEnd <= 1))
		throw std::invalid_argument("Invalid time of impact interval");

	const auto result = DoQuery(inQuery);
	switch (result.mStatus)
	{
	case TimeOfImpactStatus::Miss:
		if (result.mTime == inQuery.mEnd)
			return result;
		break;
	case TimeOfImpactStatus::Hit:
		if (inQuery.mBegin <= result.mTime && result.mTime <= inQuery.mEnd)
			return result;
		break;
	}
	throw std::logic_error("Invalid time of impact result");
}

const CapabilitySlot<ContinuousCollisionProvider> &ContinuousCollisionSlot()
{
	static const CapabilitySlot<ContinuousCollisionProvider> slot("collision.continuous");
	return slot;
}

CapabilityRegistration NoHitContinuousCollisionPlugin()
{
	return ContinuousCollisionSlot().Factory("reference.no_hit", []
											 { return std::make_unique<NoHitProvider>(); });
}
} // namespace HibikiPhysics
