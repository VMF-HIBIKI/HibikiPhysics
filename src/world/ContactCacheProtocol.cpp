#include <HibikiPhysics/ContactCacheProtocol.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace HibikiPhysics
{
namespace
{
void ValidateKey(const ContactHistoryKey &inKey)
{
	if (inKey.mBodyLo >= inKey.mBodyHi)
		throw std::invalid_argument("Contact history requires distinct, ordered body IDs");
}

bool IsFinite(Vec3 inValue)
{
	return std::isfinite(inValue.mX) && std::isfinite(inValue.mY) && std::isfinite(inValue.mZ);
}

class NullContactCache final : public ContactCacheProvider
{
	std::optional<ContactHistoryEntry> OnFind(const ContactHistoryKey &) const override { return std::nullopt; }
	void							   OnStore(const ContactHistoryKey &, const ContactHistoryEntry &) override {}
	void							   OnReset() noexcept override {}
};
} // namespace

ContactHistoryKey MakeContactHistoryKey(std::uint64_t inBodyA, std::uint64_t inBodyB, std::uint64_t inFeatureId)
{
	ContactHistoryKey key{std::min(inBodyA, inBodyB), std::max(inBodyA, inBodyB), inFeatureId};
	ValidateKey(key);
	return key;
}

std::optional<ContactHistoryEntry> ContactCacheProvider::Find(const ContactHistoryKey &inKey) const
{
	ValidateKey(inKey);
	return OnFind(inKey);
}

void ContactCacheProvider::Store(const ContactHistoryKey &inKey, const ContactHistoryEntry &inEntry)
{
	ValidateKey(inKey);
	if (inEntry.mFirstSeenStep > inEntry.mLastSeenStep)
		throw std::invalid_argument("Contact history step range is reversed");
	if (!IsFinite(inEntry.mP0) || !std::isfinite(inEntry.mLambda[0]) || !std::isfinite(inEntry.mLambda[1]))
		throw std::invalid_argument("Contact history requires finite position and resistance");
	if (inEntry.mTangentBasis)
	{
		const auto &[u, v] = *inEntry.mTangentBasis;
		constexpr double tolerance = 1e-8;
		if (!(IsFinite(u) && IsFinite(v) && std::abs(u.Dot(u) - 1) <= tolerance && std::abs(v.Dot(v) - 1) <= tolerance && std::abs(u.Dot(v)) <= tolerance))
			throw std::invalid_argument("Contact history requires an orthonormal tangent basis");
	}
	OnStore(inKey, inEntry);
}

void ContactCacheProvider::Reset() noexcept
{
	OnReset();
}

const CapabilitySlot<ContactCacheProvider> &ContactCacheSlot()
{
	static const CapabilitySlot<ContactCacheProvider> slot("hibiki.contact_cache");
	return slot;
}

CapabilityRegistration NullContactCachePlugin()
{
	return ContactCacheSlot().Factory("hibiki.null_contact_cache", []
									  { return std::make_unique<NullContactCache>(); });
}
} // namespace HibikiPhysics
