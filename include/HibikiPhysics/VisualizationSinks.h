#pragma once

#include <HibikiPhysics/Visualization.h>
#include <deque>
#include <functional>
#include <iosfwd>

namespace HibikiPhysics
{
class MemoryVisualizationSink final : public VisualizationSink
{
  public:
	MemoryVisualizationSink(std::size_t inMaxFrames, VisualizationWorldFilter inFilter);
	// Finish reading borrowed frames before the next Submit or Clear.
	[[nodiscard]] const std::deque<VisualizationFrame> &GetFrames() const noexcept { return mFrames; }
	[[nodiscard]] std::size_t							GetMaxFrames() const noexcept { return mMaxFrames; }
	[[nodiscard]] std::uint64_t							GetDroppedFrameCount() const noexcept { return mDropped; }
	void												Clear() noexcept;

  private:
	void						   OnScene(const VisualizationScene &) override {}
	void						   OnFrame(const VisualizationFrame &inFrame) override;
	std::size_t					   mMaxFrames;
	std::deque<VisualizationFrame> mFrames;
	std::uint64_t				   mDropped = 0;
};

class JsonlVisualizationSink final : public VisualizationSink
{
  public:
	// File streams must be opened in binary mode. A borrowed stream must outlive the sink.
	JsonlVisualizationSink(std::ostream &ioOutput, VisualizationWorldFilter inFilter);
	JsonlVisualizationSink(std::unique_ptr<std::ostream> inOutput, VisualizationWorldFilter inFilter);
	~JsonlVisualizationSink() override;

  private:
	void						  OnScene(const VisualizationScene &inScene) override;
	void						  OnFrame(const VisualizationFrame &inFrame) override;
	void						  WriteLine(std::string inLine);
	std::unique_ptr<std::ostream> mOwned;
	std::ostream				 &mOutput;
};

[[nodiscard]] CapabilityRegistration MemoryVisualizationPlugin(std::size_t inMaxFrames, VisualizationWorldFilter inFilter);
// The callable opens a fresh destination for each scope requesting the slot.
[[nodiscard]] CapabilityRegistration JsonlVisualizationPlugin(std::function<std::unique_ptr<std::ostream>()> inOpenOutput, VisualizationWorldFilter inFilter);
} // namespace HibikiPhysics
