#pragma once

#include <HibikiPhysics/Math.h>
#include <HibikiPhysics/Plugin.h>
#include <array>
#include <cstdint>
#include <optional>

namespace HibikiPhysics
{
// Use stable World-local body IDs. The feature identifies one material sample
// within the ordered pair, including subshape and sampling direction as needed.
// Reset the history scope before reusing IDs.
struct ContactHistoryKey
{
	std::uint64_t mBodyLo{}, mBodyHi{}, mFeatureId{};
	bool		  operator==(const ContactHistoryKey &) const = default;
};

[[nodiscard]] ContactHistoryKey MakeContactHistoryKey(std::uint64_t inBodyA, std::uint64_t inBodyB, std::uint64_t inFeatureId);

struct ContactHistoryEntry
{
	// Material point in world metres at the start of the last stored step.
	Vec3 mP0;
	// Resistance in newtons. World force is -basis * lambda.
	std::array<double, 2> mLambda{};
	// Ordered world-space orthonormal axes. Without a hint the consumer must
	// know the coordinate convention to interpret the original components.
	std::optional<std::array<Vec3, 2>> mTangentBasis;
	// First observation in this run and latest accepted step (initial state 0).
	std::uint64_t mFirstSeenStep{}, mLastSeenStep{};
};

// Stateful implementations need a separate scope per World. The owner resets
// that scope and commits writes only after step acceptance.
class ContactCacheProvider
{
  public:
	virtual ~ContactCacheProvider() = default;
	[[nodiscard]] std::optional<ContactHistoryEntry> Find(const ContactHistoryKey &inKey) const;
	void											 Store(const ContactHistoryKey &inKey, const ContactHistoryEntry &inEntry);
	void											 Reset() noexcept;

  private:
	// A hit satisfies the same entry invariants as Store.
	virtual std::optional<ContactHistoryEntry> OnFind(const ContactHistoryKey &) const = 0;
	virtual void							   OnStore(const ContactHistoryKey &, const ContactHistoryEntry &) = 0;
	virtual void							   OnReset() noexcept = 0;
};

[[nodiscard]] const CapabilitySlot<ContactCacheProvider> &ContactCacheSlot();
[[nodiscard]] CapabilityRegistration					  NullContactCachePlugin();
} // namespace HibikiPhysics
