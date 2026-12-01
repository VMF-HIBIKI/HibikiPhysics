#include <HibikiPhysics/BatchScheduler.h>
#include <benchmark/benchmark.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <map>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace
{
using namespace HibikiPhysics;
using Clock = std::chrono::steady_clock;
using Nanoseconds = std::chrono::nanoseconds;

constexpr std::uint64_t Seed = 0x837D42C97732948EULL;
constexpr std::size_t	WarmupBatches = 32;
// The standard five-repetition run yields 1,000 individual batch samples.
constexpr std::int64_t	BatchesPerRepetition = 200;
constexpr std::uint64_t HeavyMultiplier = 16;

enum class Provider
{
	Sequential,
	Static,
	WorkStealing
};

enum class Load
{
	Empty,
	Short,
	Uniform,
	Concentrated,
	Shuffled
};

struct Scenario
{
	Load		mLoad;
	std::size_t mCount;
};

struct Case
{
	Scenario	mScenario;
	Provider	mProvider;
	std::size_t mWorkers;
};

const char *Name(Provider inProvider)
{
	switch (inProvider)
	{
	case Provider::Sequential:
		return "Sequential";
	case Provider::Static:
		return "Static";
	case Provider::WorkStealing:
		return "WorkStealing";
	}
	throw std::logic_error("Unknown scheduler provider");
}

const char *Name(Load inLoad)
{
	switch (inLoad)
	{
	case Load::Empty:
		return "NearEmpty";
	case Load::Short:
		return "Short";
	case Load::Uniform:
		return "Uniform";
	case Load::Concentrated:
		return "Concentrated";
	case Load::Shuffled:
		return "Shuffled";
	}
	throw std::logic_error("Unknown scheduler load");
}

CapabilityRegistration Registration(Provider inProvider, std::size_t inWorkers)
{
	switch (inProvider)
	{
	case Provider::Sequential:
		return SequentialBatchSchedulerPlugin();
	case Provider::Static:
		return StaticBatchSchedulerPlugin(inWorkers);
	case Provider::WorkStealing:
		return WorkStealingBatchSchedulerPlugin({inWorkers});
	}
	throw std::logic_error("Unknown scheduler provider");
}

std::uint64_t Compute(std::uint64_t inValue, std::uint64_t inIterations)
{
	for (std::uint64_t i = 0; i < inIterations; ++i)
	{
		inValue ^= inValue >> 13;
		inValue *= 0x2545F4914F6CDD1DULL;
		inValue ^= inValue << 17;
	}
	return inValue;
}

auto Elapsed(Clock::time_point inBegin)
{
	return std::chrono::duration_cast<Nanoseconds>(Clock::now() - inBegin).count();
}

struct Calibration
{
	std::uint64_t mIterationsPerMicrosecond;
	std::int64_t  mClockOverheadNs;
	double		  mTrialNsPerIteration;
};

Calibration Calibrate()
{
	constexpr std::uint64_t trials = 256;
	constexpr std::uint64_t iterations = 4096;
	std::array<double, 9>	times{};
	for (auto &time : times)
	{
		const auto start = Clock::now();
		for (std::uint64_t i = 0; i < trials; ++i)
		{
			auto value = Compute(Seed + i, iterations);
			benchmark::DoNotOptimize(value);
		}
		time = static_cast<double>(Elapsed(start)) / static_cast<double>(trials * iterations);
	}
	std::ranges::sort(times);
	const auto					  nsPerIteration = times[times.size() / 2];
	std::array<std::int64_t, 257> clock{};
	for (auto &sample : clock)
		sample = Elapsed(Clock::now());
	std::ranges::sort(clock);
	return {std::max(std::uint64_t{1}, static_cast<std::uint64_t>(1000.0 / nsPerIteration + 0.5)),
			clock[clock.size() / 2], nsPerIteration};
}

std::vector<std::uint64_t> WorkFor(Scenario inScenario, std::uint64_t inUnit)
{
	switch (inScenario.mLoad)
	{
	case Load::Empty:
		return std::vector<std::uint64_t>(inScenario.mCount, 0);
	case Load::Short:
		return std::vector<std::uint64_t>(inScenario.mCount, 3 * inUnit);
	case Load::Uniform:
		return std::vector<std::uint64_t>(inScenario.mCount, 52 * inUnit);
	case Load::Concentrated:
	case Load::Shuffled:
	{
		std::vector<std::uint64_t> work(inScenario.mCount, 4 * inUnit);
		std::fill_n(work.begin(), inScenario.mCount / 8, work.front() * HeavyMultiplier);
		if (inScenario.mLoad == Load::Shuffled)
		{
			std::mt19937_64 rng(Seed);
			std::ranges::shuffle(work, rng);
		}
		return work;
	}
	}
	throw std::logic_error("Unknown scheduler load");
}

struct ExecutorSample
{
	std::thread::id mExecutor{};
	std::uint64_t	mWork = 0;
	std::int64_t	mActiveNs = 0;
};

std::string Env(const char *inName)
{
#ifdef _WIN32
	char *value = nullptr;
	if (_dupenv_s(&value, nullptr, inName) != 0)
		throw std::runtime_error("Failed to read benchmark environment");
	const std::unique_ptr<char, decltype(&std::free)> owner(value, &std::free);
	return value ? value : "";
#else
	const auto *value = std::getenv(inName);
	return value ? value : "";
#endif
}

struct Output
{
	Output()
	{
		auto prefix = Env("HIBIKI_SCHEDULER_OUTPUT");
		if (prefix.empty())
			prefix = "scheduler";
		mSamples.open(prefix + "-samples.csv");
		mExecutors.open(prefix + "-executors.csv");
		mSamples.exceptions(std::ios::badbit | std::ios::failbit);
		mExecutors.exceptions(std::ios::badbit | std::ios::failbit);
		mSamples << "load,provider,workers,count,repetition,batch,wall_ns\n";
		mExecutors << "load,provider,workers,count,repetition,executor,is_caller,iterations,active_ns\n";
	}

	std::ofstream mSamples;
	std::ofstream mExecutors;
};

std::string RowPrefix(Case inCase, std::size_t inRepetition)
{
	return std::string(Name(inCase.mScenario.mLoad)) + ',' + Name(inCase.mProvider) + ',' + std::to_string(inCase.mWorkers) + ',' +
		   std::to_string(inCase.mScenario.mCount) + ',' + std::to_string(inRepetition) + ',';
}

double SampleAt(const std::vector<std::int64_t> &inSorted, std::size_t inPercentile)
{
	return static_cast<double>(inSorted[(inSorted.size() * inPercentile + 99) / 100 - 1]);
}

void Diagnose(const BatchScheduler &inScheduler, const std::vector<std::uint64_t> &inWork, const std::string &inPrefix,
			  std::vector<std::uint64_t> &ioOutputs, Output &ioReport)
{
	std::vector<ExecutorSample> samples(inWork.size());
	inScheduler.Run(inWork.size(), [&](std::size_t i)
					{
		const auto began = Clock::now();
		ioOutputs[i] = Compute(Seed + i, inWork[i]);
		samples[i] = {std::this_thread::get_id(), inWork[i], Elapsed(began)}; });
	std::map<std::thread::id, ExecutorSample> totals;
	for (const auto &sample : samples)
	{
		auto &total = totals[sample.mExecutor];
		total.mWork += sample.mWork;
		total.mActiveNs += sample.mActiveNs;
	}
	const auto caller = std::this_thread::get_id();
	for (const auto &[id, total] : totals)
		ioReport.mExecutors << inPrefix << id << ',' << (id == caller) << ',' << total.mWork << ',' << total.mActiveNs << '\n';
	ioReport.mExecutors.flush();
}

void Measure(benchmark::State &ioState, Case inCase, std::size_t inRepetition, bool inSmoke)
{
	static const auto					   calibration = Calibrate();
	const auto							   count = inCase.mScenario.mCount;
	const auto							   work = WorkFor(inCase.mScenario, calibration.mIterationsPerMicrosecond);
	std::vector<std::uint64_t>			   outputs(count);
	std::vector<std::int64_t>			   samples(static_cast<std::size_t>(ioState.max_iterations));
	const std::function<void(std::size_t)> task = [&](std::size_t i)
	{ outputs[i] = Compute(Seed + i, work[i]); };

	CapabilityConfig config;
	config.Add(Registration(inCase.mProvider, inCase.mWorkers));
	Dependencies needs;
	BatchSchedulerSlot().Declare(needs);
	const auto	starting = Clock::now();
	const auto	scope = config.Build(needs);
	const auto	constructionNs = Elapsed(starting);
	const auto &scheduler = BatchSchedulerSlot().Get(scope);

	for (std::size_t warmup = 0; warmup < WarmupBatches; ++warmup)
		scheduler.Run(count, task);
	std::size_t batch = 0;
	for ([[maybe_unused]] auto iteration : ioState)
	{
		const auto began = Clock::now();
		scheduler.Run(count, task);
		const auto time = Elapsed(began);
		samples[batch++] = time;
		ioState.SetIterationTime(static_cast<double>(time) * 1e-9);
	}

	std::uint64_t checksum = 0;
	for (std::size_t i = 0; i < count; ++i)
	{
		if (outputs[i] != Compute(Seed + i, work[i]))
			throw std::runtime_error("Scheduler output differed from the sequential checksum");
		checksum += outputs[i];
	}
	benchmark::DoNotOptimize(checksum);
	ioState.SetLabel("checksum=" + std::to_string(checksum));
	ioState.SetItemsProcessed(ioState.iterations() * static_cast<std::int64_t>(count));
	ioState.counters["construct_ns"] = static_cast<double>(constructionNs);
	ioState.counters["clock_overhead_ns"] = static_cast<double>(calibration.mClockOverheadNs);
	ioState.counters["calibrated_ns_per_iteration"] = calibration.mTrialNsPerIteration;
	ioState.counters["iterations_per_us"] = static_cast<double>(calibration.mIterationsPerMicrosecond);
	ioState.counters["work_iterations"] = static_cast<double>(std::accumulate(work.begin(), work.end(), std::uint64_t{0}));
	ioState.counters["warmup_batches"] = WarmupBatches;
	ioState.counters["seed_hi"] = static_cast<double>(Seed >> 32);
	ioState.counters["seed_lo"] = static_cast<double>(Seed & 0xFFFFFFFF);

	if (!inSmoke)
	{
		static Output report;
		const auto	  prefix = RowPrefix(inCase, inRepetition);
		for (std::size_t i = 0; i < batch; ++i)
			report.mSamples << prefix << i << ',' << samples[i] << '\n';
		report.mSamples.flush();
		if (inCase.mScenario.mLoad == Load::Concentrated || inCase.mScenario.mLoad == Load::Shuffled)
			Diagnose(scheduler, work, prefix, outputs, report);
	}

	std::ranges::sort(samples);
	ioState.counters["median_ns"] = SampleAt(samples, 50);
	ioState.counters["p95_ns"] = SampleAt(samples, 95);
	ioState.counters["p99_ns"] = SampleAt(samples, 99);
}

void Register(Case inCase, bool inSmoke)
{
	const auto name = std::string(Name(inCase.mScenario.mLoad)) + '/' + Name(inCase.mProvider) +
					  "/N:" + std::to_string(inCase.mScenario.mCount) + "/W:" + std::to_string(inCase.mWorkers);
	benchmark::RegisterBenchmark(name, [inCase, inSmoke, repetition = std::size_t{0}](benchmark::State &ioState) mutable
								 { Measure(ioState, inCase, ++repetition, inSmoke); })
		->UseManualTime()
		->Unit(benchmark::kMicrosecond)
		->Iterations(inSmoke ? 8 : BatchesPerRepetition);
}

[[maybe_unused]] const bool sRegistered = []
{
	const bool smoke = Env("HIBIKI_SCHEDULER_SMOKE") == "1";
	if (smoke)
	{
		for (const auto provider : {Provider::Sequential, Provider::Static, Provider::WorkStealing})
			Register({{Load::Short, 16}, provider, provider == Provider::Sequential ? 1u : 2u}, true);
		return true;
	}

	constexpr std::array scenarios{
		Scenario{Load::Empty, 16}, Scenario{Load::Empty, 64}, Scenario{Load::Empty, 256},
		Scenario{Load::Short, 16}, Scenario{Load::Short, 64}, Scenario{Load::Short, 256},
		Scenario{Load::Uniform, 64}, Scenario{Load::Uniform, 256}, Scenario{Load::Uniform, 1024},
		Scenario{Load::Concentrated, 64}, Scenario{Load::Concentrated, 256},
		Scenario{Load::Shuffled, 64}, Scenario{Load::Shuffled, 256}};
	std::vector<std::size_t> workers{1, 2, 4, 8, std::max(1u, std::thread::hardware_concurrency())};
	std::ranges::sort(workers);
	workers.erase(std::ranges::unique(workers).begin(), workers.end());
	for (std::size_t i = 0; i < scenarios.size(); ++i)
	{
		const auto scenario = scenarios[i];
		Register({scenario, Provider::Sequential, 1}, false);
		for (const auto count : workers)
		{
			const auto first = i % 2 == 0 ? Provider::Static : Provider::WorkStealing;
			const auto second = first == Provider::Static ? Provider::WorkStealing : Provider::Static;
			Register({scenario, first, count}, false);
			Register({scenario, second, count}, false);
		}
	}
	return true;
}();
} // namespace
