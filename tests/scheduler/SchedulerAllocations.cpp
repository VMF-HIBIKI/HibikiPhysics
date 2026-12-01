#include <HibikiPhysics/BatchScheduler.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <new>
#include <thread>

#ifdef _WIN32
#include <malloc.h>
#endif

namespace
{
std::atomic<bool>		 sTracking{false};
std::atomic<std::size_t> sAllocations{0};

void *TryAllocate(std::size_t inSize, std::size_t inAlignment)
{
	if (inSize == 0)
		inSize = 1;
	if (inAlignment == 0)
		return std::malloc(inSize);
#ifdef _WIN32
	return _aligned_malloc(inSize, inAlignment);
#else
	if (inSize > std::numeric_limits<std::size_t>::max() - (inAlignment - 1))
		return nullptr;
	const auto rounded = (inSize + inAlignment - 1) & ~(inAlignment - 1);
	return std::aligned_alloc(inAlignment, rounded);
#endif
}

void *Allocate(std::size_t inSize, std::size_t inAlignment = 0)
{
	for (;;)
	{
		if (auto *memory = TryAllocate(inSize, inAlignment))
		{
			if (sTracking.load(std::memory_order_relaxed))
				sAllocations.fetch_add(1, std::memory_order_relaxed);
			return memory;
		}
		const auto handler = std::get_new_handler();
		if (!handler)
			throw std::bad_alloc{};
		handler();
	}
}

void *AllocateNoThrow(std::size_t inSize, std::size_t inAlignment = 0) noexcept
{
	try
	{
		return Allocate(inSize, inAlignment);
	}
	catch (...)
	{
		return nullptr;
	}
}

void FreeAligned(void *inMemory) noexcept
{
#ifdef _WIN32
	_aligned_free(inMemory);
#else
	std::free(inMemory);
#endif
}
} // namespace

void *operator new(std::size_t inSize)
{
	return Allocate(inSize);
}
void *operator new[](std::size_t inSize)
{
	return Allocate(inSize);
}
void *operator new(std::size_t inSize, std::align_val_t inAlignment)
{
	return Allocate(inSize, static_cast<std::size_t>(inAlignment));
}
void *operator new[](std::size_t inSize, std::align_val_t inAlignment)
{
	return Allocate(inSize, static_cast<std::size_t>(inAlignment));
}
void *operator new(std::size_t inSize, const std::nothrow_t &) noexcept
{
	return AllocateNoThrow(inSize);
}
void *operator new[](std::size_t inSize, const std::nothrow_t &) noexcept
{
	return AllocateNoThrow(inSize);
}
void *operator new(std::size_t inSize, std::align_val_t inAlignment, const std::nothrow_t &) noexcept
{
	return AllocateNoThrow(inSize, static_cast<std::size_t>(inAlignment));
}
void *operator new[](std::size_t inSize, std::align_val_t inAlignment, const std::nothrow_t &) noexcept
{
	return AllocateNoThrow(inSize, static_cast<std::size_t>(inAlignment));
}

void operator delete(void *inMemory) noexcept
{
	std::free(inMemory);
}
void operator delete[](void *inMemory) noexcept
{
	std::free(inMemory);
}
void operator delete(void *inMemory, std::size_t) noexcept
{
	std::free(inMemory);
}
void operator delete[](void *inMemory, std::size_t) noexcept
{
	std::free(inMemory);
}
void operator delete(void *inMemory, const std::nothrow_t &) noexcept
{
	std::free(inMemory);
}
void operator delete[](void *inMemory, const std::nothrow_t &) noexcept
{
	std::free(inMemory);
}
void operator delete(void *inMemory, std::align_val_t) noexcept
{
	FreeAligned(inMemory);
}
void operator delete[](void *inMemory, std::align_val_t) noexcept
{
	FreeAligned(inMemory);
}
void operator delete(void *inMemory, std::size_t, std::align_val_t) noexcept
{
	FreeAligned(inMemory);
}
void operator delete[](void *inMemory, std::size_t, std::align_val_t) noexcept
{
	FreeAligned(inMemory);
}
void operator delete(void *inMemory, std::align_val_t, const std::nothrow_t &) noexcept
{
	FreeAligned(inMemory);
}
void operator delete[](void *inMemory, std::align_val_t, const std::nothrow_t &) noexcept
{
	FreeAligned(inMemory);
}

namespace
{
void ProbeAllocations()
{
	constexpr auto alignment = std::align_val_t{64};
	::operator delete(::operator new(1));
	::operator delete[](::operator new[](2));
	::operator delete(::operator new(3, alignment), alignment);
	::operator delete[](::operator new[](4, alignment), alignment);
	::operator delete(::operator new(5, std::nothrow), std::nothrow);
	::operator delete[](::operator new[](6, std::nothrow), std::nothrow);
	::operator delete(::operator new(7, alignment, std::nothrow), alignment, std::nothrow);
	::operator delete[](::operator new[](8, alignment, std::nothrow), alignment, std::nothrow);
}
} // namespace

int main()
{
	using namespace HibikiPhysics;
	const WorkStealingThreadPool pool({4});
	const auto					 scheduler = MakeWorkStealingBatchScheduler({4});
	const auto					 caller = std::this_thread::get_id();
	std::atomic<bool>			 allocatedOnWorker{false};
	sTracking = true;
	ProbeAllocations();
	pool.ParallelFor(2, [&](std::size_t inIndex)
					 {
		if (inIndex == 0)
		{
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
			while (!allocatedOnWorker && std::chrono::steady_clock::now() < deadline)
				std::this_thread::yield();
		}
		if (std::this_thread::get_id() != caller && !allocatedOnWorker.exchange(true))
			ProbeAllocations(); });
	sTracking = false;
	if (!allocatedOnWorker || sAllocations != 16)
	{
		std::cerr << "Allocation probe expected 16 allocations, counted " << sAllocations << '\n';
		return 1;
	}

	std::atomic<std::uint64_t>			   checksum{0};
	const std::function<void(std::size_t)> small = [&checksum](std::size_t index)
	{ checksum.fetch_add(index + 1, std::memory_order_relaxed); };
	const std::function<void(std::size_t)> nested = [&](std::size_t)
	{ pool.ParallelFor(5, small); };
	const auto run = [&]
	{
		for (const auto count : {0u, 1u, 16u, 1024u})
		{
			scheduler->Run(count, small);
			pool.ParallelFor(count, small);
		}
		scheduler->Run(8, nested);
	};
	for (int i = 0; i < 32; ++i)
		run();

	std::atomic<bool>			start{false};
	std::atomic<unsigned>		warmed{0};
	std::atomic<unsigned>		finished{0};
	std::array<std::jthread, 3> clients;
	for (auto &client : clients)
		client = std::jthread([&](std::stop_token stop)
							  {
			run();
			++warmed;
			while (!start && !stop.stop_requested())
				std::this_thread::yield();
			if (stop.stop_requested())
				return;
			for (int i = 0; i < 128; ++i)
				run();
			++finished; });
	while (warmed != clients.size())
		std::this_thread::yield();
	sAllocations = 0;
	sTracking = true;
	start = true;
	for (int i = 0; i < 128; ++i)
		run();
	while (finished != clients.size())
		std::this_thread::yield();
	sTracking = false;
	const auto count = sAllocations.load();
	std::cout << "C++ allocation probe across all threads: " << count << " allocations, checksum=" << checksum << '\n';
	return count == 0 ? 0 : 1;
}
