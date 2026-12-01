#pragma once

#include <HibikiPhysics/SnapshotCodec.h>
#include <array>

namespace HibikiPhysics
{
struct SnapshotManifest
{
	std::string				  mVersion;
	std::array<std::byte, 32> mBuild;
	// Model and parameters, execution configuration, operation layout, input layout.
	std::array<std::vector<std::byte>, 4> mSections;
};

struct SnapshotWorld
{
	WorldIndex							mIndex;
	WorldState							mState;
	std::vector<std::optional<double>>	mInputs;
	std::vector<std::vector<std::byte>> mOperations;
};

struct SnapshotImage
{
	SnapshotManifest		   mManifest;
	std::size_t				   mWorldCount;
	std::vector<SnapshotWorld> mRecords;
};

struct SnapshotReadLimits
{
	const SnapshotManifest &mExpectedManifest;
	std::size_t				mWorldCount;
	std::size_t				mPoints;
	std::size_t				mInputs;
	std::size_t				mOperations;
};

class SnapshotArchive
{
  public:
	virtual ~SnapshotArchive() = default;
	virtual std::vector<std::byte> Pack(const SnapshotImage &inImage) const = 0;
	virtual SnapshotImage		   Unpack(std::span<const std::byte> inBytes, const SnapshotReadLimits &inLimits) const = 0;
};

enum class SnapshotParticipation
{
	Stateless,
	Reconstructible,
	OperationState,
	Unsupported
};

// Describe each selected external provider. Build and configuration must identify
// every behavior that affects continuation, including captures of flow callbacks.
// The sequential scheduler, reference flow and CPU archive reserve their built-in IDs.
struct SnapshotParticipant
{
	std::string			   mSlot;
	std::string			   mImplementation;
	std::string			   mBuild;
	std::vector<std::byte> mConfiguration;
	SnapshotParticipation  mState = SnapshotParticipation::Stateless;
	// Required for OperationState. Names the operation that owns persistent history.
	std::string mOperation;
};

struct SnapshotOptions
{
	std::optional<CapabilityRegistration> mReplacement;
	std::vector<SnapshotParticipant>	  mParticipants;
};

[[nodiscard]] const CapabilitySlot<const SnapshotArchive> &SnapshotSlot();
[[nodiscard]] CapabilityRegistration					   CpuSnapshotPlugin();
} // namespace HibikiPhysics
