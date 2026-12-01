#include <HibikiPhysics/VisualizationSinks.h>
#include <limits>

namespace HibikiPhysics
{
namespace
{
std::size_t CheckCapacity(std::size_t inCapacity)
{
	if (inCapacity == 0)
		throw std::invalid_argument("maxFrames must be positive");
	return inCapacity;
}
} // namespace
MemoryVisualizationSink::MemoryVisualizationSink(std::size_t inMaxFrames, VisualizationWorldFilter inFilter)
	: VisualizationSink(std::move(inFilter)), mMaxFrames(CheckCapacity(inMaxFrames))
{
}

void MemoryVisualizationSink::OnFrame(const VisualizationFrame &inFrame)
{
	mFrames.push_back(inFrame);
	if (mFrames.size() > mMaxFrames)
	{
		mFrames.pop_front();
		if (mDropped < std::numeric_limits<std::uint64_t>::max())
			++mDropped;
	}
}

void MemoryVisualizationSink::Clear() noexcept
{
	mFrames.clear();
	mDropped = 0;
}

CapabilityRegistration MemoryVisualizationPlugin(std::size_t inMaxFrames, VisualizationWorldFilter inFilter)
{
	CheckCapacity(inMaxFrames);
	return VisualizationSinkSlot().Factory("hibiki.visualization.memory", [inMaxFrames, filter = std::move(inFilter)]
										   { return std::make_unique<MemoryVisualizationSink>(inMaxFrames, filter); });
}
} // namespace HibikiPhysics
