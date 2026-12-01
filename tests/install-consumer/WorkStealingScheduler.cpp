#include <HibikiPhysics/BatchScheduler.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cfenv>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <source_location>
#include <span>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif

namespace
{
using namespace HibikiPhysics;
using namespace std::chrono_literals;

void Check(bool inCondition, const std::source_location &inLocation = std::source_location::current())
{
	if (!inCondition)
		throw std::runtime_error("Check failed at line " + std::to_string(inLocation.line()));
}

template <class Predicate>
void Await(Predicate inReady)
{
	const auto deadline = std::chrono::steady_clock::now() + 5s;
	while (!inReady())
	{
		Check(std::chrono::steady_clock::now() < deadline);
		std::this_thread::yield();
	}
}

template <class Submit>
void ExactOnce(std::size_t inCount, Submit inSubmit, bool inInline = false)
{
	std::vector<std::atomic<unsigned>> visits(inCount);
	const auto						   caller = std::this_thread::get_id();
	inSubmit(inCount, [&](std::size_t inIndex)
			 {
		Check(inIndex < inCount);
		Check(visits[inIndex].fetch_add(1, std::memory_order_relaxed) == 0);
		if (inInline || inIndex == 0)
			Check(std::this_thread::get_id() == caller); });
	for (const auto &visit : visits)
		Check(visit.load(std::memory_order_relaxed) == 1);
}

void IgnoreIndex(std::size_t)
{
}

std::uint64_t SubnormalBits()
{
	volatile double normal = std::numeric_limits<double>::min();
	volatile double subnormal = std::numeric_limits<double>::denorm_min();
	return std::bit_cast<std::uint64_t>(normal * 0.5 + subnormal);
}

void Contract()
{
	static_assert(!std::movable<WorkStealingThreadPool>);
	const auto hardware = static_cast<std::size_t>(std::max(1u, std::thread::hardware_concurrency()));
	for (const std::size_t workers : {1u, 2u, 4u, 0u})
	{
		const std::size_t			 expected = workers == 0 ? hardware : workers;
		const WorkStealingThreadPool pool({workers});
		const auto					 scheduler = MakeWorkStealingBatchScheduler({workers});
		Check(pool.GetWorkerCount() == expected);
		for (const auto count : std::array<std::size_t, 6>{0, 1, expected - 1, expected, expected + 1, 10000})
		{
			ExactOnce(count, [&](auto n, auto &&task)
					  { pool.ParallelFor(n, task); }, expected == 1 || count == 1);
			ExactOnce(count, [&](auto n, auto &&task)
					  { scheduler->Run(n, task); }, expected == 1 || count == 1);
		}
	}

	const WorkStealingThreadPool pool({2});
	pool.ParallelFor(2, IgnoreIndex);
	pool.ParallelFor(1, [n = std::make_unique<int>(0)](std::size_t) mutable
					 { Check(++*n == 1); });
	std::size_t rvalueVisits = 0;
	pool.ParallelFor(1, [&](std::size_t &&inIndex)
					 {
		Check(inIndex == 0);
		++rvalueVisits; });
	Check(rvalueVisits == 1);

	const auto		caller = std::this_thread::get_id();
	const auto		rounding = std::fegetround();
	const auto		subnormal = SubnormalBits();
	std::thread::id worker;
	for (int batch = 0; batch < 8; ++batch)
	{
		std::array<std::thread::id, 2> actual{};
		std::atomic<unsigned>		   entered{0};
		pool.ParallelFor(2, [&](std::size_t index)
						 {
			actual[index] = std::this_thread::get_id();
			Check(std::fegetround() == rounding && SubnormalBits() == subnormal);
			++entered;
			Await([&] { return entered == 2; }); });
		Check(actual[0] == caller && actual[1] != caller);
		if (batch == 0)
			worker = actual[1];
		Check(actual[1] == worker);
	}

	std::atomic<bool> stolen{false};
	pool.ParallelFor(64, [&](std::size_t index)
					 {
		if (index == 0)
			Await([&] { return stolen.load(); });
		if (index == 1)
		{
			Check(std::this_thread::get_id() == worker);
			stolen = true;
		} });
}

struct TaskError
{
	std::size_t mId;
};

void Exceptions()
{
	const WorkStealingThreadPool pool({2});
	for (const std::size_t thrower : {0u, 1u})
	{
		std::atomic<unsigned> entered{0};
		std::atomic<bool>	  throwing{false};
		std::atomic<bool>	  released{false};
		std::atomic<bool>	  finished{false};
		std::jthread		  release([&](std::stop_token stop)
									  {
			while (!throwing && !stop.stop_requested())
				std::this_thread::yield();
			std::this_thread::sleep_for(20ms);
			released = true; });
		try
		{
			pool.ParallelFor(2, [&](std::size_t index)
							 {
				++entered;
				Await([&] { return entered == 2; });
				if (index == thrower)
				{
					throwing = true;
					throw TaskError{index};
				}
				Await([&] { return released.load(); });
				finished = true; });
			Check(false);
		}
		catch (const TaskError &error)
		{
			Check(error.mId == thrower && finished);
		}
		ExactOnce(64, [&](auto n, auto &&task)
				  { pool.ParallelFor(n, task); });
	}

	// Both callbacks throw after entering. The winning exception is unspecified.
	std::atomic<unsigned> entered{0};
	try
	{
		pool.ParallelFor(2, [&](std::size_t index)
						 {
			++entered;
			Await([&] { return entered == 2; });
			throw TaskError{index}; });
		Check(false);
	}
	catch (const TaskError &error)
	{
		Check(error.mId < 2 && entered == 2);
	}

	for (const auto count : {std::size_t{10000}, std::numeric_limits<std::size_t>::max()})
	{
		const WorkStealingThreadPool wider({4});
		std::atomic<unsigned>		 visits{0};
		try
		{
			wider.ParallelFor(count, [&](std::size_t index)
							  {
				Check(index < count);
				++visits;
				throw TaskError{index}; });
			Check(false);
		}
		catch (const TaskError &error)
		{
			Check(error.mId < count && visits >= 1 && visits <= 4);
		}
		ExactOnce(17, [&](auto n, auto &&task)
				  { wider.ParallelFor(n, task); });
	}
}

void Reentry()
{
	const WorkStealingThreadPool first({4});
	const WorkStealingThreadPool other({2});
	std::atomic<unsigned>		 entered{0};
	first.ParallelFor(4, [&](std::size_t index)
					  {
		const auto executor = std::this_thread::get_id();
		++entered;
		Await([&] { return entered == 4; });
		first.ParallelFor(3, [&](std::size_t i)
		{
			other.ParallelFor(2, [&](std::size_t j)
			{
				first.ParallelFor(4, [&](std::size_t k)
				{
					Check(i < 3 && j < 2 && k < 4 && std::this_thread::get_id() == executor);
				});
			});
		});
		try
		{
			other.ParallelFor(2, [&](std::size_t) { throw TaskError{index}; });
			Check(false);
		}
		catch (const TaskError &error)
		{
			Check(error.mId == index);
		} });

	for (const auto count : {1u, 2u})
	{
		try
		{
			first.ParallelFor(count, [&](std::size_t)
							  { other.ParallelFor(8, [](std::size_t)
												  { throw TaskError{71}; }); });
			Check(false);
		}
		catch (const TaskError &error)
		{
			Check(error.mId == 71);
		}
	}

	const WorkStealingThreadPool single({1});
	single.ParallelFor(2, [&](std::size_t)
					   {
		const auto executor = std::this_thread::get_id();
		first.ParallelFor(5, [&](std::size_t) { Check(std::this_thread::get_id() == executor); }); });
}

void Lifecycle()
{
	try
	{
		const WorkStealingThreadPool huge({std::numeric_limits<std::size_t>::max()});
		Check(false);
	}
	catch (const std::length_error &)
	{
	}
	for (unsigned pass = 0; pass < 96; ++pass)
	{
		const WorkStealingThreadPool pool({4});
		if (pass % 3 == 0)
			continue;
		if (pass % 3 == 1)
			std::this_thread::sleep_for(2ms);
		for (unsigned batch = 0; batch < 8; ++batch)
		{
			std::array<unsigned, 64> stack{};
			pool.ParallelFor(stack.size(), [&](std::size_t index)
							 { stack.at(index) = pass + batch; });
			Check(std::ranges::all_of(stack, [&](auto value)
									  { return value == pass + batch; }));
		}
		try
		{
			pool.ParallelFor(64, [](std::size_t)
							 { throw TaskError{71}; });
			Check(false);
		}
		catch (const TaskError &error)
		{
			Check(error.mId == 71);
		}
	}

	CapabilityConfig config;
	config.Add(WorkStealingBatchSchedulerPlugin({4}));
	Dependencies needs;
	BatchSchedulerSlot().Declare(needs);
	const auto first = config.Build(needs);
	{
		const auto second = config.Build(needs);
		Check(&BatchSchedulerSlot().Get(first) != &BatchSchedulerSlot().Get(second));
	}
	ExactOnce(100, [&](auto n, auto &&task)
			  { BatchSchedulerSlot().Get(first).Run(n, task); });
}

constexpr std::uint64_t StressSeed = 0x48A3D6294BF7125FULL;
constexpr std::size_t	StressRounds = 6000;
constexpr std::size_t	StressClients = 4;

std::uint64_t Mix(std::uint64_t inValue)
{
	inValue ^= inValue >> 30;
	inValue *= 0xbf58476d1ce4e5b9ULL;
	inValue ^= inValue >> 27;
	inValue *= 0x94d049bb133111ebULL;
	return inValue ^ (inValue >> 31);
}

void StressClient(const BatchScheduler &inScheduler, std::size_t inWorkers, std::size_t inClient, std::atomic<std::size_t> &ioCompleted)
{
	std::array<std::atomic<unsigned>, 2048>	 visits{};
	std::array<std::uint64_t, visits.size()> outputs{};
	for (std::size_t round = 0; round < StressRounds; ++round)
	{
		const auto							  marker = inClient * StressRounds + round;
		const auto							  random = Mix(StressSeed + marker);
		constexpr std::array<std::size_t, 12> counts{0, 1, 2, 3, 4, 7, 8, 12, 16, 24, 48, 64};
		const auto							  count = round % 257 == 0 ? visits.size() : counts[random % counts.size()];
		const bool							  inject = count > 0 && random % 19 == 0;
		for (std::size_t i = 0; i < count; ++i)
			visits[i].store(0, std::memory_order_relaxed);
		try
		{
			bool threw = false;
			try
			{
				inScheduler.Run(count, [&](std::size_t index)
								{
					Check(index < count && visits[index].fetch_add(1, std::memory_order_relaxed) == 0);
					if (inject && index == (random >> 8) % count)
						throw TaskError{marker};
					auto value = Mix(random + index);
					const auto work = (value & 15) + 1;
					for (std::uint64_t i = 0; i < work; ++i)
						value = Mix(value);
					outputs[index] = value | 1; });
			}
			catch (const TaskError &error)
			{
				Check(inject && error.mId == marker);
				threw = true;
			}
			Check(threw == inject);
			for (std::size_t i = 0; i < count; ++i)
				Check(threw ? visits[i] <= 1 : visits[i] == 1 && outputs[i] != 0);
		}
		catch (const std::exception &error)
		{
			throw std::runtime_error("seed=" + std::to_string(StressSeed) + " W=" + std::to_string(inWorkers) +
									 " N=" + std::to_string(count) + " client=" + std::to_string(inClient) +
									 " round=" + std::to_string(round) + " " + error.what());
		}
		ioCompleted.fetch_add(1, std::memory_order_relaxed);
	}
}

#ifdef _WIN32
void PrintMemory(std::size_t inWorkers, std::size_t inCompleted)
{
	PROCESS_MEMORY_COUNTERS_EX counters{};
	Check(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters), sizeof(counters)) != 0);
	std::cout << "W=" << inWorkers << " batches=" << inCompleted << " private_bytes=" << counters.PrivateUsage
			  << " peak_working_set_bytes=" << counters.PeakWorkingSetSize << '\n';
}
#endif

void Stress()
{
	const auto hardware = static_cast<std::size_t>(std::max(1u, std::thread::hardware_concurrency()));
	Check(hardware <= std::numeric_limits<std::size_t>::max() / 2);
	std::array<std::size_t, 5> settings{1, 2, 4, hardware, 2 * hardware};
	std::ranges::sort(settings);
	const auto uniqueEnd = std::ranges::unique(settings).begin();
	for (const auto workers : std::span(settings.begin(), uniqueEnd))
	{
		const auto									  scheduler = MakeWorkStealingBatchScheduler({workers});
		std::atomic<bool>							  start{false};
		std::atomic<std::size_t>					  completed{0};
		std::array<std::exception_ptr, StressClients> failures{};
		std::array<std::jthread, StressClients>		  callers;
		for (std::size_t client = 0; client < callers.size(); ++client)
			callers[client] = std::jthread([&, client](std::stop_token stop)
										   {
				try
				{
					Await([&] { return start || stop.stop_requested(); });
					if (!stop.stop_requested())
						StressClient(*scheduler, workers, client, completed);
				}
				catch (...)
				{
					failures[client] = std::current_exception();
				} });
		start = true;
#ifdef _WIN32
		const auto deadline = std::chrono::steady_clock::now() + 10s;
		for (const auto milestone : {StressClients * 100, StressClients * StressRounds / 2})
		{
			while (completed < milestone && std::chrono::steady_clock::now() < deadline)
				std::this_thread::sleep_for(1ms);
			PrintMemory(workers, completed);
		}
#endif
		for (auto &caller : callers)
			caller.join();
		for (const auto &failure : failures)
			if (failure)
				std::rethrow_exception(failure);
		Check(completed == StressClients * StressRounds);
#ifdef _WIN32
		PrintMemory(workers, completed);
#endif
		std::cout << "seed=" << StressSeed << " W=" << workers << " passed " << completed << " batches\n";
	}
}
} // namespace

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	const std::string_view test(argv[1]);
	try
	{
		if (test == "contract")
			Contract();
		else if (test == "exception")
			Exceptions();
		else if (test == "reentry")
			Reentry();
		else if (test == "lifecycle")
			Lifecycle();
		else if (test == "stress")
			Stress();
		else
			return 2;
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "scheduler." << test << ": " << error.what() << '\n';
		return 1;
	}
}
