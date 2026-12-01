#pragma once

#include <HibikiPhysics/Math.h>
#include <HibikiPhysics/Plugin.h>
#include <cstdint>
#include <variant>
#include <vector>

namespace HibikiPhysics
{
// World indices are stable logical indices. All seed and fingerprint bit patterns are valid.
// Hosts compute FNV-1a 64 over the provider's versioned canonical configuration bytes
// (offset 14695981039346656037, prime 1099511628211). The identity configuration is empty.
// For replay, retain the configuration, implementation ID and version, and baseline scene version.
struct DomainRandomizationRequest
{
	std::uint64_t mMasterSeed{};
	std::uint64_t mWorldIndex{};
	std::uint64_t mConfigFingerprint{};
};

enum class DomainParameterId : std::uint32_t
{
	VelocityScale = 1,
	InitialPosition = 2
};

// Absolute values. VelocityScale uses index zero; InitialPosition uses a zero-based point index.
struct DomainParameterOverride
{
	DomainParameterId		   mParameter{};
	std::uint64_t			   mElementIndex{};
	std::variant<double, Vec3> mValue;
};

struct DomainRandomizationResult
{
	DomainRandomizationRequest			 mReplay;
	std::vector<DomainParameterOverride> mOverrides;
};

class DomainRandomizationProvider
{
  public:
	virtual ~DomainRandomizationProvider() = default;
	// Returns owned entries sorted by (parameter, index). Invalid entries throw invalid_argument.
	// The host checks scene bounds before applying the complete table.
	[[nodiscard]] DomainRandomizationResult Resolve(const DomainRandomizationRequest &inRequest) const;

  private:
	// Implementations must resolve each request independently and must not retain its reference.
	virtual std::vector<DomainParameterOverride> DoResolve(const DomainRandomizationRequest &inRequest) const = 0;
};

[[nodiscard]] const CapabilitySlot<DomainRandomizationProvider> &DomainRandomizationSlot();
[[nodiscard]] CapabilityRegistration							 IdentityDomainRandomizationPlugin();
} // namespace HibikiPhysics
