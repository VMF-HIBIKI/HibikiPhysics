#pragma once

#include <HibikiPhysics/World.h>
#include <functional>
#include <stdexcept>

namespace HibikiPhysics
{
enum class SnapshotErrorCode
{
	SnapshotUnavailable,
	UnsupportedParticipant,
	UnsupportedOperation,
	UnsupportedFormat,
	Truncated,
	CorruptArchive,
	BuildMismatch,
	ConfigMismatch,
	InvalidWorldSet,
	InvalidState,
	CodecFailure
};

class SnapshotError : public std::runtime_error
{
  public:
	SnapshotError(SnapshotErrorCode inCode, std::string inMessage, std::optional<WorldIndex> inWorld = {},
				  std::string inOperation = {}, std::optional<std::size_t> inOffset = {})
		: std::runtime_error(std::move(inMessage)), mCode(inCode), mWorld(inWorld),
		  mOperation(std::move(inOperation)), mOffset(inOffset) {}
	[[nodiscard]] SnapshotErrorCode			 code() const noexcept { return mCode; }
	[[nodiscard]] std::optional<WorldIndex>	 world() const noexcept { return mWorld; }
	[[nodiscard]] const std::string			&operation() const noexcept { return mOperation; }
	[[nodiscard]] std::optional<std::size_t> offset() const noexcept { return mOffset; }

  private:
	SnapshotErrorCode		   mCode;
	std::optional<WorldIndex>  mWorld;
	std::string				   mOperation;
	std::optional<std::size_t> mOffset;
};

// Borrows the current block for the duration of Decode. Reads little-endian fields.
class BoundedReader
{
  public:
	explicit BoundedReader(std::span<const std::byte> inBytes) noexcept : mBytes(inBytes) {}
	[[nodiscard]] std::size_t  Remaining() const noexcept { return mBytes.size() - mOffset; }
	[[nodiscard]] std::size_t  Offset() const noexcept { return mOffset; }
	std::span<const std::byte> ReadBytes(std::uint64_t inSize);
	std::uint8_t			   ReadU8();
	std::uint32_t			   ReadU32();
	std::uint64_t			   ReadU64();
	double					   ReadDouble();

  private:
	std::span<const std::byte> mBytes;
	std::size_t				   mOffset = 0;
};

// Change implementation identity when update semantics change, even if the state
// schema is unchanged. Configuration bytes canonically identify frozen parameters.
struct OperationIdentity
{
	std::string mImplementation;
	std::string mSchema;
	// A new schema starts at version 1 unless the codec specifies another version.
	std::uint32_t		   mVersion = 1;
	std::vector<std::byte> mConfiguration;
};

// Encode all mutable history. Decode validates fields and returns an independent
// value. Both callbacks may be invoked concurrently by separate scenes.
template <class T>
struct OperationCodec
{
	OperationIdentity																					  mIdentity;
	std::function<std::vector<std::byte>(const T &)>													  mEncode;
	std::function<T(BoundedReader &, WorldIndex, const CompiledModel &, const CompiledWorldParameters &)> mDecode;
};
} // namespace HibikiPhysics
