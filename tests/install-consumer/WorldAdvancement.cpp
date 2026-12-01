#include <HibikiPhysics/Scene.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <iostream>
#include <limits>
#include <source_location>
#include <thread>

namespace
{
using namespace HibikiPhysics;

void Check(bool inCondition, const std::source_location &inLocation = std::source_location::current())
{
	if (!inCondition)
		throw std::runtime_error("Check failed at line " + std::to_string(inLocation.line()));
}

template <class Exception, class Action>
void ExpectError(Action inAction, std::string_view inFragment, const std::source_location &inLocation = std::source_location::current())
{
	try
	{
		inAction();
	}
	catch (const Exception &error)
	{
		if (std::string_view(error.what()).find(inFragment) == std::string_view::npos)
			throw std::runtime_error("Unexpected diagnostic at line " + std::to_string(inLocation.line()) + ": " + error.what());
		return;
	}
	throw std::runtime_error("Missing exception at line " + std::to_string(inLocation.line()));
}

bool SamePoint(Vec3 inLeft, Vec3 inRight)
{
	return inLeft.mX == inRight.mX && inLeft.mY == inRight.mY && inLeft.mZ == inRight.mZ;
}

bool SameState(const WorldState &inLeft, const WorldState &inRight)
{
	return inLeft.mTime == inRight.mTime && inLeft.mAcceptedSteps == inRight.mAcceptedSteps &&
		   std::ranges::equal(inLeft.mPositions, inRight.mPositions, SamePoint);
}

bool SameRequest(AdvanceRequest inLeft, AdvanceRequest inRight)
{
	if (inLeft.index() != inRight.index())
		return false;
	if (const auto *step = std::get_if<StepBy>(&inLeft))
		return step->mDuration == std::get<StepBy>(inRight).mDuration;
	return std::get<AdvanceTo>(inLeft).mTime == std::get<AdvanceTo>(inRight).mTime;
}

bool SameAdvance(const AdvanceResult &inLeft, const AdvanceResult &inRight)
{
	return SameRequest(inLeft.mRequest, inRight.mRequest) && inLeft.mCommittedTime == inRight.mCommittedTime &&
		   inLeft.mAcceptedSteps == inRight.mAcceptedSteps && inLeft.mStatus == inRight.mStatus && inLeft.mReason == inRight.mReason;
}

SceneConfig MakeConfig(std::size_t inCount)
{
	SceneConfig config;
	config.mModel.mReferenceVelocities = {{1, 2, 4}, {-2, 4, -1}};
	config.mWorlds.clear();
	for (WorldIndex i = 0; i < inCount; ++i)
	{
		const auto offset = static_cast<double>(i);
		config.mWorlds.push_back({{offset - 0.5}, {{offset, 1, -2}, {3, offset, 5}}});
	}
	return config;
}

void Isolation()
{
	auto config = MakeConfig(3);
	config.mCapabilities.Replace(StaticBatchSchedulerPlugin(2));
	auto batch = CompileScene(config);
	auto singleConfig = config;
	singleConfig.mWorlds = {config.mWorlds[1]};
	auto single = CompileScene(singleConfig);

	Check(&batch.GetModel(0) == &batch.GetModel(1) && &batch.GetModel(1) == &batch.GetModel(2));
	Check(&batch.GetParameters(0) != &batch.GetParameters(1) &&
		  batch.GetParameters(0).mVelocityScale == -0.5 && batch.GetParameters(1).mVelocityScale == 0.5 &&
		  SamePoint(batch.GetParameters(0).mVelocities[1], {1, -2, 0.5}) &&
		  SamePoint(batch.GetParameters(1).mVelocities[1], {-1, 2, -0.5}));
	const auto untouched = batch.ReadState(0);
	Check(SamePoint(untouched.mPositions[0], {0, 1, -2}) && SamePoint(batch.ReadState(1).mPositions[0], {1, 1, -2}));
	Check(SameState(single.ReadState(0), batch.ReadState(1)));

	for (const AdvanceRequest request : {AdvanceRequest{StepBy{0.25}}, AdvanceRequest{AdvanceTo{1.0}}, AdvanceRequest{AdvanceTo{1.0}}, AdvanceRequest{AdvanceTo{0.5}}, AdvanceRequest{StepBy{0.5}}})
	{
		const auto direct = single.Advance(0, request);
		const auto results = batch.AdvanceBatch(std::array<WorldIndex, 2>{2, 1}, request);
		Check(results.size() == 2 && results[0].mWorld == 2 && results[1].mWorld == 1 && direct.mWorld == 0);
		Check(SameAdvance(direct, results[1]) && SameState(single.ReadState(0), batch.ReadState(1)));
		Check(SameState(untouched, batch.ReadState(0)));
	}
	Check(batch.ReadState(1).mTime == 1.5 && batch.ReadState(1).mAcceptedSteps == 3);
}

void Advancement()
{
	auto	   scene = CompileScene(MakeConfig(4));
	const auto untouched = scene.ReadState(3);
	Check(scene.AdvanceBatch({}, StepBy{0.5}).empty());
	Check(scene.Advance(0, StepBy{1.0}).mStatus == AdvanceStatus::Accepted);
	Check(scene.Advance(1, StepBy{2.0}).mStatus == AdvanceStatus::Accepted);
	const auto mixed = scene.AdvanceBatch(std::array<WorldIndex, 3>{1, 2, 0}, AdvanceTo{1.0});
	Check(mixed.size() == 3 && mixed[0].mWorld == 1 && mixed[1].mWorld == 2 && mixed[2].mWorld == 0);
	Check(mixed[0].mStatus == AdvanceStatus::Rejected && mixed[0].mReason == AdvanceReason::TargetInPast && mixed[0].mCommittedTime == 2.0 && mixed[0].mAcceptedSteps == 1);
	Check(mixed[1].mStatus == AdvanceStatus::Accepted && mixed[1].mReason == AdvanceReason::None && mixed[1].mCommittedTime == 1.0 && mixed[1].mAcceptedSteps == 1);
	Check(mixed[2].mStatus == AdvanceStatus::AlreadyAtTarget && mixed[2].mReason == AdvanceReason::None && mixed[2].mCommittedTime == 1.0 && mixed[2].mAcceptedSteps == 1);
	for (const auto &result : mixed)
	{
		const auto state = scene.ReadState(result.mWorld);
		Check(state.mTime == result.mCommittedTime && state.mAcceptedSteps == result.mAcceptedSteps);
		Check(SameRequest(result.mRequest, AdvanceTo{1.0}));
	}
	Check(SameState(scene.ReadState(3), untouched));

	std::array<WorldState, 4> before{scene.ReadState(0), scene.ReadState(1), scene.ReadState(2), scene.ReadState(3)};
	ExpectError<std::out_of_range>([&]
								   { (void)scene.Advance(4, StepBy{0.5}); }, "4");
	ExpectError<std::out_of_range>([&]
								   { (void)scene.AdvanceBatch(std::array<WorldIndex, 2>{0, 4}, StepBy{0.5}); }, "4");
	ExpectError<std::invalid_argument>([&]
									   { (void)scene.AdvanceBatch(std::array<WorldIndex, 2>{1, 1}, StepBy{0.5}); }, "Duplicate World index: 1");
	ExpectError<std::out_of_range>([&]
								   { (void)scene.GetModel(4); }, "4");
	ExpectError<std::out_of_range>([&]
								   { (void)scene.GetParameters(4); }, "4");
	ExpectError<std::out_of_range>([&]
								   { (void)scene.ReadState(4); }, "4");
	const auto infinity = std::numeric_limits<double>::infinity();
	const auto nan = std::numeric_limits<double>::quiet_NaN();
	for (const double duration : {0.0, -0.5, infinity, -infinity, nan})
	{
		ExpectError<std::invalid_argument>([&]
										   { (void)scene.Advance(0, StepBy{duration}); }, "StepBy");
		ExpectError<std::invalid_argument>([&]
										   { (void)scene.AdvanceBatch(std::array<WorldIndex, 1>{0}, StepBy{duration}); }, "StepBy");
	}
	for (const double target : {-0.5, infinity, -infinity, nan})
	{
		ExpectError<std::invalid_argument>([&]
										   { (void)scene.Advance(0, AdvanceTo{target}); }, "AdvanceTo");
		ExpectError<std::invalid_argument>([&]
										   { (void)scene.AdvanceAll(AdvanceTo{target}); }, "AdvanceTo");
		ExpectError<std::invalid_argument>([&]
										   { (void)scene.AdvanceBatch({}, AdvanceTo{target}); }, "AdvanceTo");
	}
	for (WorldIndex i = 0; i < before.size(); ++i)
		Check(SameState(scene.ReadState(i), before[i]));

	const auto all = scene.AdvanceAll(StepBy{0.5});
	Check(all.size() == before.size());
	for (WorldIndex i = 0; i < all.size(); ++i)
	{
		Check(all[i].mWorld == i && all[i].mStatus == AdvanceStatus::Accepted && all[i].mReason == AdvanceReason::None &&
			  all[i].mCommittedTime == before[i].mTime + 0.5 && all[i].mAcceptedSteps == before[i].mAcceptedSteps + 1);
	}

	const auto	maximum = std::numeric_limits<double>::max();
	SceneConfig limits;
	limits.mWorlds[0].mParameters.mVelocityScale = 0;
	auto clock = CompileScene(limits);
	Check(clock.Advance(0, AdvanceTo{maximum}).mCommittedTime == maximum);
	const auto fullClock = clock.ReadState(0);
	const auto overflow = clock.Advance(0, StepBy{maximum});
	Check(overflow.mStatus == AdvanceStatus::Rejected && overflow.mReason == AdvanceReason::TimeOverflow &&
		  overflow.mCommittedTime == maximum && overflow.mAcceptedSteps == 1 && SameState(clock.ReadState(0), fullClock));
	const auto rounded = clock.AdvanceAll(StepBy{1.0}).front();
	Check(rounded.mStatus == AdvanceStatus::Rejected && rounded.mReason == AdvanceReason::TimeNotAdvanced &&
		  rounded.mCommittedTime == maximum && rounded.mAcceptedSteps == 1 && SameState(clock.ReadState(0), fullClock));

	limits.mModel.mReferenceVelocities = {{1, 0, 0}, {0, maximum, 0}};
	limits.mWorlds = {{{1}, {{1, 0, 0}, {0, maximum, 0}}}, {{0}, {{2, 3, 4}, {5, 6, 7}}}};
	limits.mCapabilities.Replace(StaticBatchSchedulerPlugin(2));
	auto	   points = CompileScene(limits);
	const auto previous = points.ReadState(0);
	const auto rejected = points.Advance(0, StepBy{1.0});
	Check(rejected.mStatus == AdvanceStatus::Rejected && rejected.mReason == AdvanceReason::StateNotFinite &&
		  rejected.mCommittedTime == 0 && rejected.mAcceptedSteps == 0 && SameState(points.ReadState(0), previous));
	const auto partial = points.AdvanceBatch(std::array<WorldIndex, 2>{1, 0}, StepBy{2.0});
	Check(partial[1].mStatus == AdvanceStatus::Rejected && partial[1].mReason == AdvanceReason::StateNotFinite &&
		  partial[1].mCommittedTime == 0 && partial[1].mAcceptedSteps == 0 && SameState(points.ReadState(0), previous));
	Check(partial[0].mStatus == AdvanceStatus::Accepted && points.ReadState(1).mTime == 2.0 && points.ReadState(1).mAcceptedSteps == 1);
}

enum class Mode
{
	Reverse,
	Duplicate,
	Missing,
	OutOfRange,
	Throw,
	ConcurrentDuplicate
};

class TestScheduler final : public BatchScheduler
{
  public:
	explicit TestScheduler(Mode inMode) : mMode(inMode) {}

	void Run(std::size_t inCount, const std::function<void(std::size_t)> &inTask) const override
	{
		const auto mode = std::exchange(mMode, Mode::Reverse);
		const auto swallow = [&](std::size_t index)
		{
			try
			{
				inTask(index);
			}
			catch (const std::logic_error &)
			{
				// The host must remember protocol failures even if a provider catches them.
			}
		};
		if (mode == Mode::ConcurrentDuplicate)
		{
			std::jthread other(swallow, 0);
			swallow(0);
			other.join();
			for (std::size_t i = 1; i < inCount; ++i)
				inTask(i);
			return;
		}
		if (mode == Mode::OutOfRange)
			swallow(inCount);
		if (mode == Mode::Throw)
		{
			inTask(0);
			throw std::runtime_error("test scheduler failed");
		}
		for (auto i = inCount; i > 0; --i)
		{
			if (mode != Mode::Missing || i > 1)
				inTask(i - 1);
			if (mode == Mode::Duplicate)
				swallow(i - 1);
		}
	}

  private:
	mutable Mode mMode;
};

CapabilityRegistration TestSchedulerPlugin(Mode inMode)
{
	return BatchSchedulerSlot().Factory("test.scheduler", [inMode]
										{ return std::make_unique<TestScheduler>(inMode); });
}

void ProbeScheduler(CapabilityRegistration inRegistration, std::size_t inExecutors)
{
	CapabilityConfig config;
	config.Add(std::move(inRegistration));
	Dependencies needs;
	BatchSchedulerSlot().Declare(needs);
	const auto	scope = config.Build(needs);
	const auto &scheduler = BatchSchedulerSlot().Get(scope);
	scheduler.Run(0, [](std::size_t)
				  { throw std::runtime_error("work on empty batch"); });

	std::array<std::atomic<int>, 5>	 calls{};
	std::array<std::thread::id, 5>	 threads{};
	std::array<std::atomic<bool>, 5> completed{};
	std::atomic<std::size_t>		 cursor{0};
	std::array<std::size_t, 5>		 order{};
	const auto						 deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
	const auto						 task = [&](std::size_t index)
	{
		Check(index < calls.size());
		const auto position = cursor.fetch_add(1);
		Check(position < order.size() && calls[index].fetch_add(1) == 0);
		// Keep the first callback on each executor alive until they all enter.
		while (cursor < inExecutors && std::chrono::steady_clock::now() < deadline)
			std::this_thread::yield();
		Check(cursor >= inExecutors);
		order[position] = index;
		threads[index] = std::this_thread::get_id();
		completed[index].store(true);
	};
	scheduler.Run(calls.size(), task);
	Check(cursor == order.size() && threads[0] == std::this_thread::get_id());
	std::size_t distinct = 0;
	for (std::size_t i = 0; i < calls.size(); ++i)
	{
		Check(calls[i] == 1 && completed[i]);
		const auto previous = std::span(threads).first(i);
		if (std::ranges::find(previous, threads[i]) == previous.end())
			++distinct;
		if (inExecutors == 1)
			Check(order[i] == i);
	}
	Check(distinct == inExecutors);

	ExpectError<std::runtime_error>([&]
									{ scheduler.Run(2, [](std::size_t index)
													{
			if (index == 1)
				throw std::runtime_error("task failure"); }); }, "task failure");
}

void ProbeExceptionalJoin()
{
	auto config = DefaultSceneCapabilities();
	config.Replace(StaticBatchSchedulerPlugin(2));
	Dependencies needs;
	BatchSchedulerSlot().Declare(needs);
	const auto	scope = config.Build(needs);
	const auto &scheduler = BatchSchedulerSlot().Get(scope);

	using namespace std::chrono_literals;
	std::atomic<bool> workerStarted{false};
	std::atomic<bool> workerFinished{false};
	ExpectError<std::runtime_error>([&]
									{ scheduler.Run(2, [&](std::size_t index)
													{
			if (index == 1)
			{
				workerStarted.store(true);
				std::this_thread::sleep_for(20ms);
				workerFinished.store(true);
				return;
			}
			const auto timeout = std::chrono::steady_clock::now() + 2s;
			while (!workerStarted && std::chrono::steady_clock::now() < timeout)
				std::this_thread::yield();
			Check(workerStarted);
			throw std::runtime_error("caller shard failure"); }); }, "caller shard failure");
	Check(workerFinished);
}

void Scheduling()
{
	ExpectError<std::invalid_argument>([]
									   { (void)StaticBatchSchedulerPlugin(0); }, "workers");
	ProbeScheduler(SequentialBatchSchedulerPlugin(), 1);
	ProbeScheduler(StaticBatchSchedulerPlugin(1), 1);
	ProbeScheduler(StaticBatchSchedulerPlugin(2), 2);
	ProbeScheduler(StaticBatchSchedulerPlugin(9), 5);
	ProbeExceptionalJoin();

	for (const std::size_t count : {1u, 2u, 5u, 9u})
	{
		for (const auto workers : {0u, 1u, 2u, 12u})
		{
			auto config = MakeConfig(count);
			auto serial = CompileScene(config);
			config.mCapabilities.Replace(workers ? StaticBatchSchedulerPlugin(workers) : TestSchedulerPlugin(Mode::Reverse));
			auto alternative = CompileScene(config);
			for (std::size_t round = 0; round < 10; ++round)
			{
				std::vector<WorldIndex> selection;
				for (auto i = count; i > 0; --i)
					if ((round + i) % 3 != 0)
						selection.push_back((round + i - 1) % count);
				const AdvanceRequest request = round % 2 == 0 ? AdvanceRequest{StepBy{0.25}} : AdvanceRequest{AdvanceTo{static_cast<double>(round) * 0.125}};
				const auto			 expected = serial.AdvanceBatch(selection, request);
				const auto			 actual = alternative.AdvanceBatch(selection, request);
				Check(actual.size() == expected.size());
				for (std::size_t i = 0; i < actual.size(); ++i)
					Check(actual[i].mWorld == selection[i] && expected[i].mWorld == selection[i] && SameAdvance(actual[i], expected[i]));
				for (WorldIndex i = 0; i < count; ++i)
					Check(SameState(alternative.ReadState(i), serial.ReadState(i)));
			}
		}
	}

	for (const auto mode : {Mode::Duplicate, Mode::Missing, Mode::OutOfRange, Mode::Throw, Mode::ConcurrentDuplicate})
	{
		auto config = MakeConfig(3);
		config.mCapabilities.Replace(TestSchedulerPlugin(mode));
		auto scene = CompileScene(config);
		Check(scene.Advance(1, StepBy{0.25}).mStatus == AdvanceStatus::Accepted);
		const std::array before{scene.ReadState(0), scene.ReadState(1), scene.ReadState(2)};
		const auto		 run = [&]
		{ (void)scene.AdvanceBatch(std::array<WorldIndex, 2>{1, 0}, StepBy{0.5}); };
		if (mode == Mode::Throw)
			ExpectError<std::runtime_error>(run, "test scheduler failed");
		else
			ExpectError<std::logic_error>(run, mode == Mode::Missing ? "did not complete task: 0" : "duplicate or out-of-range task");
		for (WorldIndex i = 0; i < before.size(); ++i)
			Check(SameState(scene.ReadState(i), before[i]));
		run();
		Check(scene.ReadState(0).mTime == 0.5 && scene.ReadState(0).mAcceptedSteps == 1 &&
			  scene.ReadState(1).mTime == 0.75 && scene.ReadState(1).mAcceptedSteps == 2 && SameState(scene.ReadState(2), before[2]));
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
		if (test == "isolation")
			Isolation();
		else if (test == "advance")
			Advancement();
		else if (test == "scheduler")
			Scheduling();
		else
			return 2;
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "world." << test << ": " << error.what() << '\n';
		return 1;
	}
}
