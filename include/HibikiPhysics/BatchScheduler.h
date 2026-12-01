#pragma once

#include <HibikiPhysics/Plugin.h>
#include <cstddef>
#include <functional>

namespace HibikiPhysics
{
class BatchScheduler
{
  public:
	virtual ~BatchScheduler() = default;

	// On success, invoke each index in [0, inCount) exactly once. Finish all
	// invocations before returning or throwing, propagate task failures, and
	// keep no reference to the task after Run.
	virtual void Run(std::size_t inCount, const std::function<void(std::size_t)> &inTask) const = 0;
};

[[nodiscard]] const CapabilitySlot<BatchScheduler> &BatchSchedulerSlot();
[[nodiscard]] CapabilityRegistration				SequentialBatchSchedulerPlugin();
[[nodiscard]] CapabilityRegistration				StaticBatchSchedulerPlugin(std::size_t inWorkers);
} // namespace HibikiPhysics
