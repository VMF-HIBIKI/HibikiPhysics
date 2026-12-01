#include <HibikiPhysics/DomainRandomizationProtocol.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace HibikiPhysics
{
namespace
{
class IdentityDomainRandomization final : public DomainRandomizationProvider
{
	std::vector<DomainParameterOverride> DoResolve(const DomainRandomizationRequest &) const override { return {}; }
};

bool Valid(const DomainParameterOverride &inEntry)
{
	switch (inEntry.mParameter)
	{
	case DomainParameterId::VelocityScale:
	{
		const auto *scale = std::get_if<double>(&inEntry.mValue);
		return inEntry.mElementIndex == 0 && scale && std::isfinite(*scale);
	}
	case DomainParameterId::InitialPosition:
	{
		const auto *point = std::get_if<Vec3>(&inEntry.mValue);
		return point && std::isfinite(point->mX) && std::isfinite(point->mY) && std::isfinite(point->mZ);
	}
	default:
		return false;
	}
}

auto Key(const DomainParameterOverride &inEntry)
{
	return std::pair{inEntry.mParameter, inEntry.mElementIndex};
}
} // namespace

DomainRandomizationResult DomainRandomizationProvider::Resolve(const DomainRandomizationRequest &inRequest) const
{
	auto entries = DoResolve(inRequest);
	std::ranges::sort(entries, {}, Key);
	const DomainParameterOverride *previous = nullptr;
	for (const auto &entry : entries)
	{
		const bool duplicate = previous && Key(*previous) == Key(entry);
		if (duplicate || !Valid(entry))
			throw std::invalid_argument(std::string(duplicate ? "Duplicate" : "Invalid") + " override for World " + std::to_string(inRequest.mWorldIndex) +
										", parameter " + std::to_string(static_cast<std::uint32_t>(entry.mParameter)) + ", element " + std::to_string(entry.mElementIndex));
		previous = &entry;
	}
	return {inRequest, std::move(entries)};
}

const CapabilitySlot<DomainRandomizationProvider> &DomainRandomizationSlot()
{
	static const CapabilitySlot<DomainRandomizationProvider> slot("hibiki.domain_randomization");
	return slot;
}

CapabilityRegistration IdentityDomainRandomizationPlugin()
{
	return DomainRandomizationSlot().Factory("hibiki.identity_domain_randomization", []
											 { return std::make_unique<IdentityDomainRandomization>(); });
}
} // namespace HibikiPhysics
