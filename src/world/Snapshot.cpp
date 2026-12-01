#include "SnapshotInternal.h"
#include <algorithm>

namespace HibikiPhysics
{
std::span<const std::byte> BoundedReader::ReadBytes(std::uint64_t inSize)
{
	if (inSize > Remaining())
		throw SnapshotError(SnapshotErrorCode::Truncated, "Field exceeds snapshot frame", {}, {}, mOffset);
	const auto bytes = mBytes.subspan(mOffset, static_cast<std::size_t>(inSize));
	mOffset += bytes.size();
	return bytes;
}

namespace
{
template <class UInt>
UInt ReadInteger(BoundedReader &ioReader)
{
	UInt	   value = 0;
	const auto bytes = ioReader.ReadBytes(sizeof(UInt));
	for (std::size_t i = 0; i < bytes.size(); ++i)
		value |= std::to_integer<UInt>(bytes[i]) << (i * 8);
	return value;
}
} // namespace
std::uint8_t BoundedReader::ReadU8()
{
	return std::to_integer<std::uint8_t>(ReadBytes(1).front());
}
std::uint32_t BoundedReader::ReadU32()
{
	return ReadInteger<std::uint32_t>(*this);
}
std::uint64_t BoundedReader::ReadU64()
{
	return ReadInteger<std::uint64_t>(*this);
}
double BoundedReader::ReadDouble()
{
	return std::bit_cast<double>(ReadU64());
}

namespace
{
using detail::SnapshotWriter;
using Code = SnapshotErrorCode;
constexpr std::string_view Magic = "HIBIKIS1";
constexpr std::size_t	   TotalOffset = 12;

std::uint32_t Checksum(std::span<const std::byte> inBytes) noexcept
{
	std::uint32_t crc = 0xffffffffU;
	for (auto byte : inBytes)
	{
		crc ^= std::to_integer<std::uint32_t>(byte);
		for (unsigned i = 0; i < 8; ++i)
			crc = (crc >> 1) ^ ((0U - (crc & 1U)) & 0x82f63b78U);
	}
	return ~crc;
}

std::uint64_t Fingerprint(std::span<const std::byte> inBytes) noexcept
{
	std::uint64_t hash = 14695981039346656037ULL;
	for (auto byte : inBytes)
		hash = (hash ^ std::to_integer<std::uint64_t>(byte)) * 1099511628211ULL;
	return hash;
}

void WriteRecord(SnapshotWriter &ioWriter, const SnapshotWorld &inRecord)
{
	SnapshotWriter frame;
	frame.U64(inRecord.mIndex);
	frame.Double(inRecord.mState.mTime);
	frame.U64(inRecord.mState.mAcceptedSteps);
	frame.Points(inRecord.mState.mPositions);
	frame.U64(inRecord.mInputs.size());
	for (auto value : inRecord.mInputs)
	{
		frame.U8(value.has_value());
		if (value)
			frame.Double(*value);
	}
	frame.U64(inRecord.mOperations.size());
	for (const auto &block : inRecord.mOperations)
		frame.Block(block);
	ioWriter.Block(frame.mData);
}

std::span<const std::byte> ReadBlock(BoundedReader &ioReader)
{
	return ioReader.ReadBytes(ioReader.ReadU64());
}

void RequireEnd(const BoundedReader &inReader)
{
	if (inReader.Remaining())
		throw SnapshotError(Code::CorruptArchive, "Trailing bytes in snapshot frame", {}, {}, inReader.Offset());
}

void CheckCount(BoundedReader &ioReader, std::size_t inExpected, std::size_t inMinimumWidth, WorldIndex inWorld)
{
	const auto count = ioReader.ReadU64();
	if (count != inExpected)
		throw SnapshotError(Code::InvalidState, "Field count differs from compiled layout", inWorld, {}, ioReader.Offset() - 8);
	if (count > ioReader.Remaining() / inMinimumWidth)
		throw SnapshotError(Code::Truncated, "Field count exceeds frame", inWorld, {}, ioReader.Offset());
}

SnapshotWorld ReadRecord(BoundedReader &ioReader, const SnapshotReadLimits &inLimits)
{
	BoundedReader frame(ReadBlock(ioReader));
	const auto	  index = frame.ReadU64();
	if (index >= inLimits.mWorldCount)
		throw SnapshotError(Code::InvalidWorldSet, "Archive World index out of range");
	SnapshotWorld world{static_cast<WorldIndex>(index), {}, {}, {}};
	world.mState.mTime = frame.ReadDouble();
	world.mState.mAcceptedSteps = frame.ReadU64();
	CheckCount(frame, inLimits.mPoints, 24, world.mIndex);
	world.mState.mPositions.reserve(inLimits.mPoints);
	for (std::size_t i = 0; i < inLimits.mPoints; ++i)
		world.mState.mPositions.push_back({frame.ReadDouble(), frame.ReadDouble(), frame.ReadDouble()});
	CheckCount(frame, inLimits.mInputs, 1, world.mIndex);
	world.mInputs.resize(inLimits.mInputs);
	for (auto &value : world.mInputs)
	{
		const auto present = frame.ReadU8();
		if (present > 1)
			throw SnapshotError(Code::CorruptArchive, "Invalid input presence flag", world.mIndex, {}, frame.Offset() - 1);
		if (present)
			value = frame.ReadDouble();
	}
	CheckCount(frame, inLimits.mOperations, 8, world.mIndex);
	world.mOperations.reserve(inLimits.mOperations);
	for (std::size_t i = 0; i < inLimits.mOperations; ++i)
	{
		const auto block = ReadBlock(frame);
		world.mOperations.emplace_back(block.begin(), block.end());
	}
	RequireEnd(frame);
	return world;
}

void ReadManifest(BoundedReader &ioReader, const SnapshotManifest &inExpected)
{
	const auto version = ReadBlock(ioReader);
	if (!std::ranges::equal(version, std::as_bytes(std::span(inExpected.mVersion))) ||
		!std::ranges::equal(ioReader.ReadBytes(32), inExpected.mBuild))
		throw SnapshotError(Code::BuildMismatch, "Project version or library build differs");
	std::array<std::uint64_t, 4> hashes;
	for (auto &hash : hashes)
		hash = ioReader.ReadU64();
	for (std::size_t i = 0; i < hashes.size(); ++i)
	{
		const auto section = ReadBlock(ioReader);
		if (Fingerprint(section) != hashes[i])
			throw SnapshotError(Code::CorruptArchive, "Manifest fingerprint differs", {}, {}, ioReader.Offset() - section.size());
		if (!std::ranges::equal(section, inExpected.mSections[i]))
			throw SnapshotError(Code::ConfigMismatch, "Incompatible " + std::string(detail::SectionNames[i]));
	}
}

class CpuSnapshotArchive final : public SnapshotArchive
{
  public:
	std::vector<std::byte> Pack(const SnapshotImage &inImage) const override
	{
		SnapshotWriter writer;
		writer.Bytes(std::as_bytes(std::span(Magic)));
		writer.U32(1);
		writer.U64(0);
		writer.U64(inImage.mWorldCount);
		writer.U64(inImage.mRecords.size());
		writer.String(inImage.mManifest.mVersion);
		writer.Bytes(inImage.mManifest.mBuild);
		for (const auto &section : inImage.mManifest.mSections)
			writer.U64(Fingerprint(section));
		for (const auto &section : inImage.mManifest.mSections)
			writer.Block(section);
		for (const auto &record : inImage.mRecords)
			WriteRecord(writer, record);
		const std::uint64_t total = writer.mData.size() + sizeof(std::uint32_t);
		for (std::size_t i = 0; i < sizeof(total); ++i)
			writer.mData[TotalOffset + i] = static_cast<std::byte>((total >> (i * 8)) & 0xff);
		writer.U32(Checksum(writer.mData));
		return std::move(writer.mData);
	}

	SnapshotImage Unpack(std::span<const std::byte> inBytes, const SnapshotReadLimits &inLimits) const override
	{
		if (inBytes.size() < 40)
			throw SnapshotError(Code::Truncated, "Snapshot header or checksum is truncated");
		const auto	  payload = inBytes.first(inBytes.size() - 4);
		BoundedReader reader(payload);
		const auto	  magic = reader.ReadBytes(8);
		const auto	  version = reader.ReadU32();
		const auto	  total = reader.ReadU64();
		if (total != inBytes.size())
			throw SnapshotError(total > inBytes.size() ? Code::Truncated : Code::CorruptArchive, "Incorrect snapshot length", {}, {}, TotalOffset);
		if (Checksum(payload) != BoundedReader(inBytes.last(4)).ReadU32())
			throw SnapshotError(Code::CorruptArchive, "Snapshot CRC-32C differs");
		if (!std::ranges::equal(magic, std::as_bytes(std::span(Magic))) || version != 1)
			throw SnapshotError(Code::UnsupportedFormat, "Unknown snapshot format");
		if (reader.ReadU64() != inLimits.mWorldCount)
			throw SnapshotError(Code::ConfigMismatch, "Incompatible model World count");
		const auto records = reader.ReadU64();
		if (records > inLimits.mWorldCount)
			throw SnapshotError(Code::InvalidWorldSet, "Too many archive Worlds");
		ReadManifest(reader, inLimits.mExpectedManifest);
		if (records > reader.Remaining() / 56)
			throw SnapshotError(Code::Truncated, "Record count exceeds snapshot length");
		SnapshotImage image{inLimits.mExpectedManifest, inLimits.mWorldCount, {}};
		image.mRecords.reserve(static_cast<std::size_t>(records));
		for (std::size_t i = 0; i < records; ++i)
			image.mRecords.push_back(ReadRecord(reader, inLimits));
		RequireEnd(reader);
		return image;
	}
};
} // namespace

const CapabilitySlot<const SnapshotArchive> &SnapshotSlot()
{
	static const CapabilitySlot<const SnapshotArchive> slot("hibiki.snapshot");
	return slot;
}

CapabilityRegistration CpuSnapshotPlugin()
{
	return SnapshotSlot().Factory("hibiki.cpu_snapshot.v1", []
								  { return std::make_unique<CpuSnapshotArchive>(); });
}
} // namespace HibikiPhysics
