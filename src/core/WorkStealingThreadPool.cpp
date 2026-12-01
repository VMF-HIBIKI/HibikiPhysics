#include <HibikiPhysics/WorkStealingThreadPool.h>
#include <algorithm>
#include <atomic>
#include <exception>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace HibikiPhysics
{
#ifdef HIBIKI_TEST_POOL_STARTUP
namespace PoolStartupTest
{
void BeforeStart(std::size_t inLane);
void ThreadEntered() noexcept;
void ThreadExited() noexcept;
} // namespace PoolStartupTest
#endif

namespace
{
constexpr std::size_t CacheLine = 64;
constexpr std::size_t MaxChunk = 8;

struct IndexRange
{
	std::size_t mBegin;
	std::size_t mEnd;
};

constexpr IndexRange Shard(std::size_t inBase, std::size_t inExtra, std::size_t inLane)
{
	const auto begin = inLane * inBase + std::min(inLane, inExtra);
	return {begin, begin + inBase + (inLane < inExtra ? 1u : 0u)};
}

constexpr auto MaxCount = std::numeric_limits<std::size_t>::max();
static_assert(Shard(MaxCount / 4, MaxCount % 4, 3).mEnd == MaxCount);
static_assert(Shard(1, 0, MaxCount - 1).mBegin == MaxCount - 1);
static_assert(Shard(1, 0, MaxCount - 1).mEnd == MaxCount);

enum MailboxState : unsigned
{
	Idle,
	Run,
	Stop
};

#if defined(_MSC_VER) && !defined(__clang__)
// Tail padding is intentional: adjacent slots must use distinct cache lines.
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
struct alignas(CacheLine) Cursor
{
	std::atomic<std::size_t> mNext{0};
	std::size_t				 mEnd = 0;
};

struct alignas(CacheLine) Mailbox
{
	std::atomic<unsigned> mState{Idle};
};

struct Lane
{
	Cursor	mCursor;
	Mailbox mMailbox;
};

struct alignas(CacheLine) Cancellation
{
	std::atomic<bool> mRequested{false};
};
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#endif

static_assert(sizeof(Lane) % CacheLine == 0);

thread_local bool sExecuting = false;

class ExecutionScope
{
  public:
	ExecutionScope() noexcept : mPrevious(std::exchange(sExecuting, true)) {}
	~ExecutionScope() { sExecuting = mPrevious; }

  private:
	bool mPrevious;
};

unsigned WaitForChange(const std::atomic<unsigned> &inState, unsigned inPrevious) noexcept
{
	for (unsigned spin = 0; spin < 64; ++spin)
	{
		const auto state = inState.load(std::memory_order_acquire);
		if (state != inPrevious)
			return state;
		if (spin >= 32 && spin % 8 == 0)
			std::this_thread::yield();
	}
	inState.wait(inPrevious, std::memory_order_acquire);
	return inState.load(std::memory_order_acquire);
}

void Publish(std::atomic<unsigned> &ioState, unsigned inState) noexcept
{
	ioState.store(inState, std::memory_order_release);
	ioState.notify_all();
}

std::unique_ptr<Lane[]> MakeLanes(std::size_t inWorkers)
{
	if (inWorkers > std::numeric_limits<std::size_t>::max() / sizeof(Lane))
		throw std::length_error("Thread pool lane capacity is too large");
	return std::make_unique<Lane[]>(inWorkers);
}
} // namespace

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push)
#pragma warning(disable : 4324) // The aligned cancellation slot has intentional padding.
#endif
struct WorkStealingThreadPool::Impl
{
	explicit Impl(std::size_t inWorkers) : mWorkers(inWorkers), mLanes(MakeLanes(inWorkers))
	{
		mThreads.reserve(mWorkers - 1);
	}

	void Start()
	{
		for (std::size_t lane = 1; lane < mWorkers; ++lane)
		{
#ifdef HIBIKI_TEST_POOL_STARTUP
			PoolStartupTest::BeforeStart(lane);
#endif
			mThreads.emplace_back([this, lane]
								  { Work(lane); });
		}
	}

	~Impl() { Shutdown(); }

	void Shutdown() noexcept
	{
		for (std::size_t i = 0; i < mThreads.size(); ++i)
			Publish(mLanes[i + 1].mMailbox.mState, Stop);
		for (auto &thread : mThreads)
			thread.join();
	}

	void Work(std::size_t inLane) noexcept
	{
#ifdef HIBIKI_TEST_POOL_STARTUP
		PoolStartupTest::ThreadEntered();
#endif
		auto &state = mLanes[inLane].mMailbox.mState;
		while (WaitForChange(state, Idle) == Run)
		{
			Execute(inLane);
			// Publish all callback effects before acknowledging completion.
			Publish(state, Idle);
		}
#ifdef HIBIKI_TEST_POOL_STARTUP
		PoolStartupTest::ThreadExited();
#endif
	}

	bool Cancelled() const noexcept
	{
		return mCancellation.mRequested.load(std::memory_order_relaxed);
	}

	void Execute(std::size_t inLane) noexcept
	{
		const ExecutionScope executing;
		try
		{
			if (inLane == 0 && !Cancelled())
				mInvoke(mContext, 0);

			auto lane = inLane;
			do
			{
				auto &cursor = mLanes[lane].mCursor;
				auto  next = cursor.mNext.load(std::memory_order_relaxed);
				while (next != cursor.mEnd && !Cancelled())
				{
					const auto length = std::clamp((cursor.mEnd - next) / 4, std::size_t{1}, MaxChunk);
					const auto end = next + length;
					// The mailbox publishes the descriptor and end. The cursor
					// only assigns disjoint chunks, so its CAS needs no fence.
					if (!cursor.mNext.compare_exchange_weak(next, end, std::memory_order_relaxed))
						continue;
					for (auto index = next; index < end && !Cancelled(); ++index)
						mInvoke(mContext, index);
					next = cursor.mNext.load(std::memory_order_relaxed);
				}
				++lane;
				if (lane == mParticipants)
					lane = 0;
			} while (lane != inLane && !Cancelled());
		}
		catch (...)
		{
			// One writer owns the exception. The caller reads it only after
			// acquiring every participating mailbox's completion.
			if (!mCancellation.mRequested.exchange(true, std::memory_order_relaxed))
				mFailure = std::current_exception();
		}
	}

	void RunBatch(std::size_t inCount, const void *inContext, Invoke inInvoke)
	{
		std::unique_lock admission(mAdmission);
		if (mWorkers == 1 || inCount == 1)
		{
			ExecuteInline(inCount, inContext, inInvoke);
			return;
		}

		mParticipants = std::min(inCount, mWorkers);
		mContext = inContext;
		mInvoke = inInvoke;
		mCancellation.mRequested.store(false, std::memory_order_relaxed);

		const auto base = inCount / mParticipants;
		const auto extra = inCount % mParticipants;
		for (std::size_t lane = 0; lane < mParticipants; ++lane)
		{
			const auto range = Shard(base, extra, lane);
			auto	  &cursor = mLanes[lane].mCursor;
			cursor.mEnd = range.mEnd;
			cursor.mNext.store(range.mBegin + (lane == 0 ? 1u : 0u), std::memory_order_relaxed);
		}
		// A worker can steal from any lane as soon as its mailbox is published.
		for (std::size_t lane = 1; lane < mParticipants; ++lane)
			Publish(mLanes[lane].mMailbox.mState, Run);
		Execute(0);
		for (std::size_t lane = 1; lane < mParticipants; ++lane)
			(void)WaitForChange(mLanes[lane].mMailbox.mState, Run);

		mContext = nullptr;
		mInvoke = nullptr;
		auto failure = std::exchange(mFailure, {});
		admission.unlock();
		if (failure)
			std::rethrow_exception(failure);
	}

	static void ExecuteInline(std::size_t inCount, const void *inContext, Invoke inInvoke)
	{
		const ExecutionScope executing;
		for (std::size_t index = 0; index < inCount; ++index)
			inInvoke(inContext, index);
	}

	const std::size_t		 mWorkers;
	std::unique_ptr<Lane[]>	 mLanes;
	std::mutex				 mAdmission;
	std::size_t				 mParticipants = 0;
	const void				*mContext = nullptr;
	Invoke					 mInvoke = nullptr;
	std::exception_ptr		 mFailure;
	std::vector<std::thread> mThreads;
	Cancellation			 mCancellation;
};
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#endif

WorkStealingThreadPool::WorkStealingThreadPool(ThreadPoolSettings inSettings)
	: mImpl(std::make_unique<Impl>(inSettings.mWorkers == 0 ? std::max(1u, std::thread::hardware_concurrency()) : inSettings.mWorkers))
{
	// Own the fully constructed Impl before starting any thread. If launching
	// one fails, mImpl unwinds through the same stop/wake/join as destruction.
	mImpl->Start();
}

WorkStealingThreadPool::~WorkStealingThreadPool() = default;

std::size_t WorkStealingThreadPool::GetWorkerCount() const noexcept
{
	return mImpl->mWorkers;
}

void WorkStealingThreadPool::RunErased(std::size_t inCount, const void *inContext, Invoke inInvoke) const
{
	if (inCount == 0)
		return;
	if (sExecuting)
		Impl::ExecuteInline(inCount, inContext, inInvoke);
	else
		mImpl->RunBatch(inCount, inContext, inInvoke);
}
} // namespace HibikiPhysics
