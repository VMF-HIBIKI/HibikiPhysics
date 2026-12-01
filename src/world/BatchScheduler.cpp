#include <HibikiPhysics/BatchScheduler.h>
#include <algorithm>
#include <atomic>
#include <exception>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace HibikiPhysics
{
namespace
{
class SequentialBatchScheduler final : public BatchScheduler
{
  public:
	void Run(std::size_t inCount, const std::function<void(std::size_t)> &inTask) const override
	{
		for (std::size_t i = 0; i < inCount; ++i)
			inTask(i);
	}
};

class StaticBatchScheduler final : public BatchScheduler
{
  public:
	explicit StaticBatchScheduler(std::size_t inWorkers) : mWorkers(inWorkers) {}

	void Run(std::size_t inCount, const std::function<void(std::size_t)> &inTask) const override
	{
		const auto workers = std::min(mWorkers, inCount);
		if (workers == 0)
			return;

		std::exception_ptr failure;
		std::atomic<bool>  cancelled{false};
		const auto		   recordFailure = [&]
		{
			if (!cancelled.exchange(true, std::memory_order_relaxed))
				failure = std::current_exception();
		};
		const auto runShard = [&](std::size_t shard)
		{
			try
			{
				const auto baseSize = inCount / workers;
				const auto extra = inCount % workers;
				const auto start = shard * baseSize + std::min(shard, extra);
				const auto end = start + baseSize + (shard < extra ? 1u : 0u);
				for (auto i = start; i < end && !cancelled.load(std::memory_order_relaxed); ++i)
					inTask(i);
			}
			catch (...)
			{
				recordFailure();
			}
		};

		std::vector<std::jthread> threads;
		threads.reserve(workers - 1);
		try
		{
			for (std::size_t i = 1; i < workers && !cancelled.load(std::memory_order_relaxed); ++i)
				threads.emplace_back(runShard, i);
			runShard(0);
		}
		catch (...)
		{
			recordFailure();
		}
		for (auto &thread : threads)
			thread.join();
		if (failure)
			std::rethrow_exception(failure);
	}

  private:
	std::size_t mWorkers;
};
class WorkStealingBatchScheduler final : public BatchScheduler
{
  public:
	explicit WorkStealingBatchScheduler(ThreadPoolSettings inSettings) : mPool(inSettings) {}

	void Run(std::size_t inCount, const std::function<void(std::size_t)> &inTask) const override
	{
		mPool.ParallelFor(inCount, inTask);
	}

  private:
	WorkStealingThreadPool mPool;
};
} // namespace

const CapabilitySlot<BatchScheduler> &BatchSchedulerSlot()
{
	static const CapabilitySlot<BatchScheduler> slot("hibiki.batch_scheduler");
	return slot;
}

CapabilityRegistration SequentialBatchSchedulerPlugin()
{
	return BatchSchedulerSlot().Factory("hibiki.sequential_batch", []
										{ return std::make_unique<SequentialBatchScheduler>(); });
}

CapabilityRegistration StaticBatchSchedulerPlugin(std::size_t inWorkers)
{
	if (inWorkers == 0)
		throw std::invalid_argument("Static batch scheduler workers must be positive: " + std::to_string(inWorkers));
	return BatchSchedulerSlot().Factory("hibiki.static_batch", [inWorkers]
										{ return std::make_unique<StaticBatchScheduler>(inWorkers); });
}
std::unique_ptr<BatchScheduler> MakeWorkStealingBatchScheduler(ThreadPoolSettings inSettings)
{
	return std::make_unique<WorkStealingBatchScheduler>(inSettings);
}

CapabilityRegistration WorkStealingBatchSchedulerPlugin(ThreadPoolSettings inSettings)
{
	return BatchSchedulerSlot().Factory("hibiki.work_stealing_batch", [inSettings]
										{ return MakeWorkStealingBatchScheduler(inSettings); });
}
} // namespace HibikiPhysics
