#pragma once

#include <HibikiPhysics/Snapshot.h>
#include <bit>
#include <limits>

namespace HibikiPhysics::detail
{
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);
std::array<std::byte, 32> LibraryBuildIdentity() noexcept;

inline constexpr std::array<std::string_view, 4> SectionNames{"model and parameters", "execution configuration", "operation layout", "input layout"};

class SnapshotWriter
{
  public:
	void U8(std::uint8_t inValue) { mData.push_back(static_cast<std::byte>(inValue)); }
	void U32(std::uint32_t inValue) { Integer(inValue); }
	void U64(std::uint64_t inValue) { Integer(inValue); }
	void Double(double inValue) { U64(std::bit_cast<std::uint64_t>(inValue)); }
	void Bytes(std::span<const std::byte> inBytes) { mData.insert(mData.end(), inBytes.begin(), inBytes.end()); }
	void Block(std::span<const std::byte> inBytes)
	{
		U64(inBytes.size());
		Bytes(inBytes);
	}
	void String(std::string_view inText) { Block(std::as_bytes(std::span(inText))); }
	void Points(std::span<const Vec3> inPoints)
	{
		U64(inPoints.size());
		for (const auto &point : inPoints)
		{
			Double(point.mX);
			Double(point.mY);
			Double(point.mZ);
		}
	}

	std::vector<std::byte> mData;

  private:
	template <class UInt>
	void Integer(UInt inValue)
	{
		for (std::size_t i = 0; i < sizeof(UInt); ++i)
			U8(static_cast<std::uint8_t>(inValue >> (8 * i)));
	}
};
} // namespace HibikiPhysics::detail
