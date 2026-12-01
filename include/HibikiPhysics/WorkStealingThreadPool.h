#pragma once

#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <utility>

namespace HibikiPhysics
{
struct ThreadPoolSettings
{
	// Total executors, including the caller. Zero selects hardware concurrency
	// with a minimum of one.
	std::size_t mWorkers = 0;
};

// A synchronous, persistent pool. External calls sharing one pool are
// serialized. Calls from within a pool callback run inline on that executor,
// even when they target a different pool. The owner must keep the pool alive
// until all calls, including those waiting to enter, have ended.
class WorkStealingThreadPool final
{
  public:
	explicit WorkStealingThreadPool(ThreadPoolSettings inSettings = {});
	~WorkStealingThreadPool();
	WorkStealingThreadPool(const WorkStealingThreadPool &) = delete;
	WorkStealingThreadPool &operator=(const WorkStealingThreadPool &) = delete;

	[[nodiscard]] std::size_t GetWorkerCount() const noexcept;

	// Invoke every index in [0, inCount) exactly once on success. Callbacks
	// may run concurrently and must synchronize their shared state. On failure,
	// stop starting work cooperatively and rethrow a task exception after all
	// active callbacks have finished. The pool never retains the callable.
	template <class F>
		requires std::invocable<F &, std::size_t>
	void ParallelFor(std::size_t inCount, F &&inTask) const
	{
		const auto task = [&inTask](std::size_t inIndex)
		{ std::invoke(inTask, std::move(inIndex)); };
		RunErased(inCount, &task, [](const void *inContext, std::size_t inIndex)
				  { (*static_cast<const decltype(task) *>(inContext))(inIndex); });
	}

  private:
	using Invoke = void (*)(const void *, std::size_t);
	void RunErased(std::size_t inCount, const void *inContext, Invoke inInvoke) const;

	struct Impl;
	std::unique_ptr<Impl> mImpl;
};
} // namespace HibikiPhysics
