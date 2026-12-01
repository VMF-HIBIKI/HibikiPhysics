#include <HibikiPhysics/Scene.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <future>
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

bool SameBits(double inLeft, double inRight)
{
	return std::bit_cast<std::uint64_t>(inLeft) == std::bit_cast<std::uint64_t>(inRight);
}

bool SamePoint(Vec3 inLeft, Vec3 inRight)
{
	return inLeft.mX == inRight.mX && inLeft.mY == inRight.mY && inLeft.mZ == inRight.mZ;
}

bool SameState(const WorldState &inLeft, const WorldState &inRight)
{
	const auto samePointBits = [](Vec3 left, Vec3 right)
	{ return SameBits(left.mX, right.mX) && SameBits(left.mY, right.mY) && SameBits(left.mZ, right.mZ); };
	return SameBits(inLeft.mTime, inRight.mTime) && inLeft.mAcceptedSteps == inRight.mAcceptedSteps &&
		   std::ranges::equal(inLeft.mPositions, inRight.mPositions, samePointBits);
}

bool SameRequest(AdvanceRequest inLeft, AdvanceRequest inRight)
{
	if (inLeft.index() != inRight.index())
		return false;
	if (const auto *step = std::get_if<StepBy>(&inLeft))
		return SameBits(step->mDuration, std::get<StepBy>(inRight).mDuration);
	return SameBits(std::get<AdvanceTo>(inLeft).mTime, std::get<AdvanceTo>(inRight).mTime);
}

bool SameAdvance(const AdvanceResult &inLeft, const AdvanceResult &inRight)
{
	return SameRequest(inLeft.mRequest, inRight.mRequest) && SameBits(inLeft.mCommittedTime, inRight.mCommittedTime) &&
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
	ConcurrentDuplicate,
	SwallowTaskFailure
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
		if (mode == Mode::SwallowTaskFailure)
		{
			for (std::size_t i = 0; i < inCount; ++i)
				swallow(i);
			return;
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

void CheckDiagnostic(const std::optional<RuntimeDiagnostic> &inError, WorldIndex inWorld, double inTime, std::uint64_t inSteps,
					 std::string_view inSource, std::string_view inCode)
{
	Check(inError && inError->mWorld == inWorld && inError->mBoundaryTime == inTime && inError->mAcceptedSteps == inSteps &&
		  inError->mSource == inSource && inError->mCode == inCode && !inError->mMessage.empty());
}

SceneConfig InputConfig()
{
	auto									  config = MakeConfig(3);
	const CapabilitySlot<const StepOperation> observer("input.observer");
	config.mCapabilities.Add(observer.Factory("input.observer.v1", []
											  {
		auto operation = MakeStepOperation<std::vector<double>>(
			"input.observer", {{"input.value", 0.0, 4.0}, {"input.off", 0.0, 1.0}, {"input.unread", 0.0, 9.0}},
			[](WorldIndex, const CompiledModel &, const CompiledWorldParameters &) { return std::vector<double>{}; },
			[](const std::vector<double> &inHistory) { return inHistory; },
			[](std::vector<double> &ioHistory, StepContext &ioStep) -> StepOutcome
			{
				Check(!ioStep.Input("input.off"));
				const auto value = ioStep.Input("input.value").value_or(1.0);
				const auto extra = ioStep.Duration() == 0.25 ? ioStep.Input("input.unread").value_or(0.0) : 0.0;
				ioHistory.push_back(value + extra);
				const auto positions = ioStep.Positions();
				for (std::size_t i = 0; i < positions.size(); ++i)
					positions[i] = positions[i] + ioStep.Parameters().mVelocities[i] * (value * ioStep.Duration());
				if (ioStep.Duration() == 0.75 && value == 3.0 && ioHistory.size() % 2 == 0)
					return StepFailure{"duration", "input value requires a shorter step"};
				return std::nullopt;
			});
		return std::make_unique<StepOperation>(std::move(operation)); }));
	config.mCapabilities.Add(StepFlowSlot().Factory(
		"input.double_observation",
		[](const StepOperation &inOperation)
		{
			return std::make_unique<StepFlow>(StepFlow{{std::cref(inOperation)}, [](StepCalls &ioCalls)
													   {
														   if (ioCalls.Run(0))
															   ioCalls.Run(0);
													   }});
		},
		observer));
	return config;
}

void Inputs()
{
	auto legacy = CompileScene(SceneConfig{});
	CheckDiagnostic(legacy.SubmitInput(0, "hibiki.reference_motion_scale", 2).mError, 0, 0.0, 0, "hibiki.reference_motion_scale", "input.disabled");

	for (const bool concurrent : {false, true})
	{
		auto config = InputConfig();
		if (concurrent)
			config.mCapabilities.Replace(StaticBatchSchedulerPlugin(2));
		const RuntimeConfig runtime{{"input.unread", "input.value"}};
		auto				scene = CompileRuntimeScene(config, runtime);
		config.mWorlds = {config.mWorlds[1]};
		auto	   single = CompileRuntimeScene(config, runtime);
		const auto history = [](const SceneRuntime &inScene, WorldIndex inWorld)
		{
			return std::any_cast<std::vector<double>>(inScene.ReadOperationState(inWorld, "input.observer"));
		};

		Check(!scene.AdvanceWithReport(1, StepBy{0.5}).mError && !single.AdvanceWithReport(0, StepBy{0.5}).mError);
		const auto before = scene.ReadState(1);
		const auto untouched = scene.ReadState(0);
		Check(!scene.SubmitInput(1, "input.value", 2.0).mError && !scene.SubmitInput(1, "input.value", 3.0).mError);
		Check(!scene.SubmitInput(0, "input.value", 0.0).mError && !scene.SubmitInput(2, "input.value", 4.0).mError);
		Check(!scene.SubmitInput(1, "input.unread", 9.0).mError);
		Check(!single.SubmitInput(0, "input.value", 3.0).mError && !single.SubmitInput(0, "input.unread", 9.0).mError);
		Check(SameState(scene.ReadState(1), before) && history(scene, 1) == std::vector<double>{1, 1});

		const auto nan = std::numeric_limits<double>::quiet_NaN();
		const auto infinity = std::numeric_limits<double>::infinity();
		CheckDiagnostic(scene.SubmitInput(1, "input.unknown", nan).mError, 1, 0.5, 1, "input.unknown", "input.disabled");
		CheckDiagnostic(scene.SubmitInput(1, "input.off", 1.0).mError, 1, 0.5, 1, "input.off", "input.disabled");
		for (const auto value : {nan, infinity, -infinity})
			CheckDiagnostic(scene.SubmitInput(1, "input.value", value).mError, 1, 0.5, 1, "input.value", "input.non_finite");
		for (const auto value : {-0.5, 4.5})
			CheckDiagnostic(scene.SubmitInput(1, "input.value", value).mError, 1, 0.5, 1, "input.value", "input.out_of_range");
		ExpectError<std::out_of_range>([&]
									   { (void)scene.SubmitInput(3, "input.value", 1.0); }, "3");
		ExpectError<std::invalid_argument>([&]
										   { (void)scene.AdvanceBatchWithReport({}, StepBy{0.0}); }, "StepBy");
		ExpectError<std::invalid_argument>([&]
										   { (void)scene.AdvanceBatchWithReport(std::array<WorldIndex, 2>{1, 1}, StepBy{0.5}); }, "Duplicate World");
		ExpectError<std::out_of_range>([&]
									   { (void)scene.AdvanceBatchWithReport(std::array<WorldIndex, 2>{1, 3}, StepBy{0.5}); }, "3");
		Check(scene.AdvanceBatchWithReport({}, StepBy{0.5}).empty());

		const auto same = scene.AdvanceWithReport(1, AdvanceTo{0.5});
		Check(same.mAdvance.mStatus == AdvanceStatus::AlreadyAtTarget && !same.mError);
		const auto past = scene.AdvanceWithReport(1, AdvanceTo{0.0});
		Check(past.mAdvance.mStatus == AdvanceStatus::Rejected && past.mAdvance.mReason == AdvanceReason::TargetInPast);
		CheckDiagnostic(past.mError, 1, 0.5, 1, "world", "world.target_in_past");

		const auto mixed = scene.AdvanceBatchWithReport(std::array<WorldIndex, 2>{2, 1}, StepBy{0.75});
		Check(mixed.size() == 2 && mixed[0].mAdvance.mWorld == 2 && mixed[0].mAdvance.mStatus == AdvanceStatus::Accepted && !mixed[0].mError);
		Check(mixed[1].mAdvance.mStatus == AdvanceStatus::Rejected && mixed[1].mAdvance.mReason == AdvanceReason::None);
		CheckDiagnostic(mixed[1].mError, 1, 0.5, 1, "input.observer", "duration");
		Check(SameState(scene.ReadState(0), untouched) && history(scene, 0).empty());
		Check(SameState(scene.ReadState(1), before) && history(scene, 1) == std::vector<double>{1, 1});
		Check(history(scene, 2) == std::vector<double>{4, 4});

		Check(single.Advance(0, StepBy{0.75}).mStatus == AdvanceStatus::Rejected);
		const auto direct = single.AdvanceWithReport(0, StepBy{0.5});
		const auto retry = scene.AdvanceBatch(std::array<WorldIndex, 2>{1, 0}, StepBy{0.5});
		Check(retry.size() == 2 && retry[0].mWorld == 1 && retry[1].mWorld == 0 && SameAdvance(direct.mAdvance, retry[0]));
		Check(retry[0].mStatus == AdvanceStatus::Accepted && retry[1].mStatus == AdvanceStatus::Accepted && !direct.mError);
		Check(SameState(single.ReadState(0), scene.ReadState(1)) && history(scene, 1) == std::vector<double>{1, 1, 3, 3});
		Check(std::ranges::equal(untouched.mPositions, scene.ReadState(0).mPositions, SamePoint) && history(scene, 0) == std::vector<double>{0, 0});

		const auto next = scene.AdvanceAllWithReport(StepBy{0.25});
		Check(next.size() == 3 && std::ranges::all_of(next, [](const auto &inReport)
													  { return inReport.mAdvance.mStatus == AdvanceStatus::Accepted && !inReport.mError; }));
		Check(single.Advance(0, StepBy{0.25}).mStatus == AdvanceStatus::Accepted && SameState(single.ReadState(0), scene.ReadState(1)));
		Check(history(scene, 0) == std::vector<double>{0, 0, 1, 1} &&
			  history(scene, 1) == std::vector<double>{1, 1, 3, 3, 1, 1} &&
			  history(scene, 2) == std::vector<double>{4, 4, 1, 1});
	}
}

struct History
{
	std::shared_ptr<std::vector<double>> mValues;
};

History CloneHistory(const History &inHistory)
{
	return {std::make_shared<std::vector<double>>(*inHistory.mValues)};
}

History ReadHistory(const SceneRuntime &inScene, WorldIndex inWorld, std::string_view inOperation)
{
	return std::any_cast<History>(inScene.ReadOperationState(inWorld, inOperation));
}

struct FlowTrace
{
	std::vector<std::string_view> mFactories;
	std::size_t					  mAInits = 0;
	std::size_t					  mBInits = 0;
};

const CapabilitySlot<const StepOperation> FlowASlot("flow.a");
const CapabilitySlot<const StepOperation> FlowBSlot("flow.b");

CapabilityRegistration OrderingFlow(FlowTrace &ioTrace, bool inRepeat)
{
	return StepFlowSlot().Factory(
		inRepeat ? "flow.repeat" : "flow.simple",
		[&ioTrace, inRepeat](const StepOperation &inB, const StepOperation &inA)
		{
			ioTrace.mFactories.push_back("flow");
			return std::make_unique<StepFlow>(StepFlow{{std::cref(inA), std::cref(inB)}, [inRepeat](StepCalls &ioCalls)
													   {
														   Check(ioCalls.World() < 2 && ioCalls.Duration() == 0.5);
														   if (inRepeat)
															   Check(ioCalls.Run(1) && ioCalls.Run(0) && ioCalls.Run(1));
														   else
															   Check(ioCalls.Run(0) && ioCalls.Run(1));
													   }});
		},
		FlowBSlot, FlowASlot);
}

SceneConfig OrderingConfig(FlowTrace &ioTrace, double inDigit)
{
	auto config = MakeConfig(2);
	config.mCapabilities.Replace(StaticBatchSchedulerPlugin(2));
	config.mCapabilities.Add(FlowBSlot.Factory(
		inDigit == 2.0 ? "flow.b.two" : "flow.b.three",
		[&ioTrace, inDigit](const StepOperation &)
		{
			ioTrace.mFactories.push_back("B");
			auto operation = MakeStepOperation<History>(
				"flow.b", {},
				[&ioTrace](WorldIndex inWorld, const CompiledModel &, const CompiledWorldParameters &inParameters)
				{
					++ioTrace.mBInits;
					return History{std::make_shared<std::vector<double>>(std::initializer_list<double>{static_cast<double>(inWorld), inParameters.mVelocityScale})};
				},
				CloneHistory,
				[inDigit](History &ioHistory, StepContext &ioStep) -> StepOutcome
				{
					Check(ioStep.World() == static_cast<WorldIndex>(ioHistory.mValues->front()));
					Check(ioStep.Duration() == 0.5 && ioStep.BoundaryTime() >= 0.0 &&
						  ioStep.Model().mReferenceVelocities.size() == ioStep.Positions().size());
					auto &x = ioStep.Positions().front().mX;
					x = 10.0 * x + inDigit;
					ioHistory.mValues->push_back(x);
					return std::nullopt;
				});
			return std::make_unique<StepOperation>(std::move(operation));
		},
		FlowASlot));
	config.mCapabilities.Add(FlowASlot.Factory("flow.a.v1", [&ioTrace]
											   {
		ioTrace.mFactories.push_back("A");
		auto operation = MakeStepOperation<int>(
			"flow.a", {},
			[&ioTrace](WorldIndex, const CompiledModel &, const CompiledWorldParameters &)
			{
				++ioTrace.mAInits;
				return 0;
			},
			[](const int &inValue) { return inValue; },
			[](int &ioCalls, StepContext &ioStep) -> StepOutcome
			{
				++ioCalls;
				auto &x = ioStep.Positions().front().mX;
				x = 10.0 * x + 1.0;
				return std::nullopt;
			});
		return std::make_unique<StepOperation>(std::move(operation)); }));
	config.mCapabilities.Add(OrderingFlow(ioTrace, true));
	return config;
}

void ExecutionFlow()
{
	FlowTrace  firstTrace;
	FlowTrace  secondTrace;
	auto	   second = CompileRuntimeScene(OrderingConfig(secondTrace, 3.0), {});
	const auto checkConstruction = [](const FlowTrace &inTrace)
	{
		Check(inTrace.mFactories == std::vector<std::string_view>{"A", "B", "flow"} && inTrace.mAInits == 2 && inTrace.mBInits == 2);
	};
	{
		auto first = CompileRuntimeScene(OrderingConfig(firstTrace, 2.0), {});
		checkConstruction(firstTrace);
		checkConstruction(secondTrace);
		const auto order = first.GetSelections();
		Check(order.size() == 4 && order[1].mSlot == "flow.a" && order[2].mSlot == "flow.b" && order[3].mSlot == "hibiki.step_flow");
		Check(order[2].mImplementation == "flow.b.two" && second.GetSelections()[2].mImplementation == "flow.b.three" &&
			  order[3].mImplementation == "flow.repeat" && !order[3].mReplaced);
		Check(*ReadHistory(first, 0, "flow.b").mValues == std::vector<double>{0.0, -0.5} &&
			  *ReadHistory(first, 1, "flow.b").mValues == std::vector<double>{1.0, 0.5});
		ExpectError<std::out_of_range>([&]
									   { (void)first.ReadOperationState(0, "flow.unknown"); }, "flow.unknown");
		ExpectError<std::out_of_range>([&]
									   { (void)first.ReadOperationState(2, "flow.a"); }, "2");

		auto	   advancing = std::async(std::launch::async, [&]
										  { return first.AdvanceAllWithReport(StepBy{0.5}); });
		const auto other = second.AdvanceAll(StepBy{0.5});
		const auto results = advancing.get();
		Check(results.size() == 2 && other.size() == 2);
		for (WorldIndex i = 0; i < results.size(); ++i)
		{
			const auto seed = static_cast<double>(i);
			const auto state = first.ReadState(i);
			Check(results[i].mAdvance.mWorld == i && results[i].mAdvance.mStatus == AdvanceStatus::Accepted && !results[i].mError);
			Check(state.mPositions.front().mX == seed * 1000.0 + 212.0 && state.mTime == 0.5 && state.mAcceptedSteps == 1);
			Check(std::any_cast<int>(first.ReadOperationState(i, "flow.a")) == 1);
			Check(*ReadHistory(first, i, "flow.b").mValues == std::vector<double>{seed, seed - 0.5, seed * 10.0 + 2.0, state.mPositions.front().mX});
			Check(other[i].mStatus == AdvanceStatus::Accepted && second.ReadState(i).mPositions.front().mX == seed * 1000.0 + 313.0);
		}
		auto copy = ReadHistory(first, 0, "flow.b");
		copy.mValues->clear();
		Check(ReadHistory(first, 0, "flow.b").mValues->size() == 4);
		checkConstruction(firstTrace);
	}
	Check(second.AdvanceWithReport(0, StepBy{0.5}).mAdvance.mStatus == AdvanceStatus::Accepted && second.ReadState(0).mPositions.front().mX == 313313.0);

	FlowTrace replacementTrace;
	auto	  config = OrderingConfig(replacementTrace, 2.0);
	config.mCapabilities.Replace(OrderingFlow(replacementTrace, false));
	auto replacement = CompileRuntimeScene(config, {});
	checkConstruction(replacementTrace);
	Check(replacement.GetSelections().back().mImplementation == "flow.simple" && replacement.GetSelections().back().mReplaced);
	Check(replacement.AdvanceWithReport(0, StepBy{0.5}).mAdvance.mStatus == AdvanceStatus::Accepted && replacement.ReadState(0).mPositions.front().mX == 12.0);
	Check(*ReadHistory(replacement, 0, "flow.b").mValues == std::vector<double>{0.0, -0.5, 12.0});
}

enum class StepFault
{
	None,
	UpdateException,
	BadIndex,
	UnknownInput,
	ForeignInput,
	EmptyCode,
	EmptyMessage
};

constexpr std::string_view RollbackOperation = "rollback.history";

SceneConfig RollbackConfig(const std::atomic<bool> &inFailClone, StepFault inFault = StepFault::None)
{
	auto									  config = MakeConfig(2);
	const CapabilitySlot<const StepOperation> history("rollback.history");
	config.mCapabilities.Add(history.Factory("rollback.history.v1", [&inFailClone, inFault]
											 {
		auto operation = MakeStepOperation<History>(
			std::string(RollbackOperation), {{"rollback.scale", 0.0, 4.0}},
			[](WorldIndex inWorld, const CompiledModel &, const CompiledWorldParameters &)
			{
				return History{std::make_shared<std::vector<double>>(1, static_cast<double>(inWorld))};
			},
			[&inFailClone](const History &inState)
			{
				if (inFailClone.load() && inState.mValues->front() == 1.0)
					throw std::runtime_error("rollback clone failed");
				return History{std::make_shared<std::vector<double>>(*inState.mValues)};
			},
			[inFault](History &ioHistory, StepContext &ioStep) -> StepOutcome
			{
				const auto value = ioStep.Input("rollback.scale").value_or(1.0);
				const auto duration = ioStep.Duration();
				const auto previousDuration = ioHistory.mValues->back();
				ioHistory.mValues->insert(ioHistory.mValues->end(), {value, duration});
				const auto positions = ioStep.Positions();
				for (auto &position : positions)
					position = position + Vec3{value * duration, value, -duration};
				if (ioStep.World() == 0 && duration == 1.0)
				{
					Check(previousDuration != duration);
					positions.back().mZ = std::numeric_limits<double>::infinity();
					return StepFailure{"requested_stop", "rollback operation rejected the candidate"};
				}
				if (ioStep.World() == 0 && duration == 2.0)
					positions.back().mZ = std::numeric_limits<double>::infinity();
				if (ioStep.World() != 1 || duration != 3.0)
					return std::nullopt;

				switch (inFault)
				{
				case StepFault::UnknownInput:
				case StepFault::ForeignInput:
					try
					{
						(void)ioStep.Input(inFault == StepFault::UnknownInput ? "rollback.unknown" : "hibiki.reference_motion_scale");
					}
					catch (const std::logic_error &)
					{
					}
					return std::nullopt;
				case StepFault::EmptyCode:
					return StepFailure{"", "reason without a code"};
				case StepFault::EmptyMessage:
					return StepFailure{"reason", ""};
				default:
					throw std::logic_error("rollback update failed");
				}
			});
		return std::make_unique<StepOperation>(std::move(operation)); }));
	config.mCapabilities.Add(StepFlowSlot().Factory(
		"rollback.flow",
		[inFault](const StepOperation &inOperation)
		{
			return std::make_unique<StepFlow>(StepFlow{{std::cref(inOperation), std::cref(ReferencePointOperation())}, [inFault](StepCalls &ioCalls)
													   {
														   if (inFault != StepFault::None && ioCalls.World() == 1 && ioCalls.Duration() == 3.0)
														   {
															   try
															   {
																   ioCalls.Run(inFault == StepFault::BadIndex ? 81 : 0);
															   }
															   catch (const std::logic_error &)
															   {
																   Check(!ioCalls.Run(1));
															   }
															   if (inFault == StepFault::UnknownInput)
																   throw std::runtime_error("later flow exception");
															   return;
														   }
														   if (!ioCalls.Run(0))
															   Check(!ioCalls.Run(0));
													   }});
		},
		history));
	return config;
}

void WarmRollbackScene(SceneRuntime &ioScene)
{
	for (WorldIndex i = 0; i < ioScene.GetWorldCount(); ++i)
	{
		const auto report = ioScene.AdvanceWithReport(i, StepBy{0.5});
		Check(report.mAdvance.mStatus == AdvanceStatus::Accepted && !report.mError);
		Check(!ioScene.SubmitInput(i, "rollback.scale", 3.0 + static_cast<double>(i)).mError);
	}
}

void CheckSameWorld(const SceneRuntime &inScene, const SceneRuntime &inControl, WorldIndex inWorld)
{
	Check(SameState(inScene.ReadState(inWorld), inControl.ReadState(inWorld)));
	Check(*ReadHistory(inScene, inWorld, RollbackOperation).mValues == *ReadHistory(inControl, inWorld, RollbackOperation).mValues);
}

void Rollback()
{
	std::atomic<bool>				 failClone{false};
	const RuntimeConfig				 runtime{{"rollback.scale", "hibiki.reference_motion_scale"}};
	const auto						 baseConfig = RollbackConfig(failClone);
	std::optional<RuntimeDiagnostic> savedError;
	{
		auto scene = CompileRuntimeScene(baseConfig, runtime);
		auto control = CompileRuntimeScene(baseConfig, runtime);
		WarmRollbackScene(scene);
		WarmRollbackScene(control);
		const auto mixed = scene.AdvanceBatchWithReport(std::array<WorldIndex, 2>{1, 0}, StepBy{1.0});
		Check(mixed.size() == 2 && mixed[0].mAdvance.mWorld == 1 && mixed[0].mAdvance.mStatus == AdvanceStatus::Accepted && !mixed[0].mError);
		Check(mixed[1].mAdvance.mStatus == AdvanceStatus::Rejected && mixed[1].mAdvance.mReason == AdvanceReason::None &&
			  mixed[1].mAdvance.mCommittedTime == 0.5 && mixed[1].mAdvance.mAcceptedSteps == 1 &&
			  SameRequest(mixed[1].mAdvance.mRequest, StepBy{1.0}));
		CheckDiagnostic(mixed[1].mError, 0, 0.5, 1, RollbackOperation, "requested_stop");
		savedError = mixed[1].mError;
		Check(control.Advance(1, StepBy{1.0}).mStatus == AdvanceStatus::Accepted);
		CheckSameWorld(scene, control, 0);
		CheckSameWorld(scene, control, 1);

		const auto nonFinite = scene.AdvanceWithReport(0, StepBy{2.0});
		Check(nonFinite.mAdvance.mStatus == AdvanceStatus::Rejected && nonFinite.mAdvance.mReason == AdvanceReason::StateNotFinite);
		CheckDiagnostic(nonFinite.mError, 0, 0.5, 1, "world", "world.state_not_finite");
		CheckSameWorld(scene, control, 0);
		Check(scene.Advance(0, StepBy{0.25}).mStatus == AdvanceStatus::Accepted);
		Check(control.Advance(0, StepBy{0.25}).mStatus == AdvanceStatus::Accepted);
		CheckSameWorld(scene, control, 0);
	}
	CheckDiagnostic(savedError, 0, 0.5, 1, RollbackOperation, "requested_stop");
	Check(savedError->mMessage == "rollback operation rejected the candidate");

	auto control = CompileRuntimeScene(baseConfig, runtime);
	WarmRollbackScene(control);
	auto retried = CompileRuntimeScene(baseConfig, runtime);
	WarmRollbackScene(retried);
	(void)retried.AdvanceAllWithReport(StepBy{0.25});
	const auto checkRetry = [&](SceneRuntime &ioScene)
	{
		CheckSameWorld(ioScene, control, 0);
		CheckSameWorld(ioScene, control, 1);
		const auto results = ioScene.AdvanceAllWithReport(StepBy{0.25});
		Check(results[0].mAdvance.mStatus == AdvanceStatus::Accepted && !results[0].mError &&
			  results[1].mAdvance.mStatus == AdvanceStatus::Accepted && !results[1].mError);
		CheckSameWorld(ioScene, retried, 0);
		CheckSameWorld(ioScene, retried, 1);
	};

	for (const bool concurrent : {false, true})
	{
		auto config = baseConfig;
		if (concurrent)
			config.mCapabilities.Replace(StaticBatchSchedulerPlugin(2));
		auto scene = CompileRuntimeScene(config, runtime);
		WarmRollbackScene(scene);
		failClone.store(true);
		ExpectError<std::runtime_error>([&]
										{ (void)scene.AdvanceAllWithReport(StepBy{0.25}); }, "clone failed");
		failClone.store(false);
		ExpectError<std::logic_error>([&]
									  { (void)scene.AdvanceAll(StepBy{3.0}); }, "update failed");
		checkRetry(scene);
	}
	for (const auto mode : {Mode::Throw, Mode::Missing, Mode::SwallowTaskFailure})
	{
		auto config = baseConfig;
		config.mCapabilities.Replace(TestSchedulerPlugin(mode));
		auto scene = CompileRuntimeScene(config, runtime);
		WarmRollbackScene(scene);
		const auto run = [&]
		{
			const auto duration = mode == Mode::SwallowTaskFailure ? 3.0 : 0.25;
			(void)scene.AdvanceBatchWithReport(std::array<WorldIndex, 2>{0, 1}, StepBy{duration});
		};
		if (mode == Mode::Throw)
			ExpectError<std::runtime_error>(run, "test scheduler failed");
		else
			ExpectError<std::logic_error>(run, mode == Mode::Missing ? "did not complete task: 0" : "did not complete task: 1");
		checkRetry(scene);
	}

	const std::array faults{
		std::pair{StepFault::UpdateException, "update failed"}, std::pair{StepFault::BadIndex, "81"},
		std::pair{StepFault::UnknownInput, "rollback.unknown"}, std::pair{StepFault::ForeignInput, "hibiki.reference_motion_scale"},
		std::pair{StepFault::EmptyCode, "code and message"}, std::pair{StepFault::EmptyMessage, "code and message"}};
	for (const auto &[fault, message] : faults)
	{
		auto scene = CompileRuntimeScene(RollbackConfig(failClone, fault), runtime);
		WarmRollbackScene(scene);
		ExpectError<std::logic_error>([&]
									  { (void)scene.AdvanceWithReport(1, StepBy{3.0}); }, message);
		ExpectError<std::logic_error>([&]
									  { (void)scene.AdvanceAllWithReport(StepBy{3.0}); }, message);
		checkRetry(scene);
	}
}

void VerifyScenario(SceneRuntime &ioExpected, SceneRuntime &ioActual)
{
	const auto compare = [&](const std::vector<AdvanceResult> &inExpected, const std::vector<AdvanceResult> &inActual)
	{
		Check(inExpected.size() == inActual.size());
		for (std::size_t i = 0; i < inExpected.size(); ++i)
			Check(inExpected[i].mWorld == inActual[i].mWorld && SameAdvance(inExpected[i], inActual[i]));
		for (WorldIndex i = 0; i < 5; ++i)
			Check(SameState(ioExpected.ReadState(i), ioActual.ReadState(i)));
	};

	compare(ioExpected.AdvanceAll(AdvanceTo{-0.0}), ioActual.AdvanceAll(AdvanceTo{-0.0}));
	for (int i = 0; i < 6; ++i)
		compare(ioExpected.AdvanceAll(StepBy{0.25}), ioActual.AdvanceAll(StepBy{0.25}));
	constexpr std::array<WorldIndex, 2> partial{3, 1};
	compare(ioExpected.AdvanceBatch(partial, StepBy{0.5}), ioActual.AdvanceBatch(partial, StepBy{0.5}));
	compare(ioExpected.AdvanceBatch({}, StepBy{0.25}), ioActual.AdvanceBatch({}, StepBy{0.25}));
	constexpr std::array<WorldIndex, 3> mixed{3, 4, 0};
	const auto							expected = ioExpected.AdvanceBatch(mixed, AdvanceTo{1.75});
	Check(expected[0].mStatus == AdvanceStatus::Rejected && expected[0].mReason == AdvanceReason::TargetInPast);
	Check(expected[1].mStatus == AdvanceStatus::Accepted && expected[2].mStatus == AdvanceStatus::Accepted);
	compare(expected, ioActual.AdvanceBatch(mixed, AdvanceTo{1.75}));
	const auto mixedAgain = ioExpected.AdvanceBatch(mixed, AdvanceTo{1.75});
	Check(mixedAgain[0].mStatus == AdvanceStatus::Rejected && mixedAgain[1].mStatus == AdvanceStatus::AlreadyAtTarget &&
		  mixedAgain[2].mStatus == AdvanceStatus::AlreadyAtTarget);
	compare(mixedAgain, ioActual.AdvanceBatch(mixed, AdvanceTo{1.75}));
}

void WorkStealing()
{
	ProbeScheduler(WorkStealingBatchSchedulerPlugin({1}), 1);
	ProbeScheduler(WorkStealingBatchSchedulerPlugin({4}), 4);
	const auto base = MakeConfig(5);
	auto	   config = base;
	config.mCapabilities.Replace(WorkStealingBatchSchedulerPlugin({4}));
	auto	   serial = CompileScene(base);
	auto	   pooled = CompileScene(config);
	const auto selections = pooled.GetSelections();
	const auto selection = std::ranges::find(selections, "hibiki.batch_scheduler", &PluginContext::Selection::mSlot);
	Check(selection != selections.end() && selection->mImplementation == "hibiki.work_stealing_batch" && selection->mReplaced);
	VerifyScenario(serial, pooled);

	config.mCapabilities = base.mCapabilities;
	config.mCapabilities.Replace(StaticBatchSchedulerPlugin(4));
	auto staticallyScheduled = CompileScene(config);
	serial = CompileScene(base);
	VerifyScenario(serial, staticallyScheduled);

	const auto owner = MakeWorkStealingBatchScheduler({4});
	config.mCapabilities = base.mCapabilities;
	config.mCapabilities.Replace(BatchSchedulerSlot().Borrow("test.shared_cpu", *owner));
	std::atomic<bool>				  start{false};
	std::array<std::exception_ptr, 2> errors{};
	std::array<std::jthread, 2>		  callers;
	for (std::size_t i = 0; i < callers.size(); ++i)
		callers[i] = std::jthread([&, i](std::stop_token stop)
								  {
			try
			{
				auto actual = CompileScene(config);
				auto expected = CompileScene(base);
				while (!start && !stop.stop_requested())
					std::this_thread::yield();
				if (!stop.stop_requested())
					VerifyScenario(expected, actual);
			}
			catch (...)
			{
				errors[i] = std::current_exception();
			} });
	start = true;
	for (auto &call : callers)
		call.join();
	for (const auto &error : errors)
		if (error)
			std::rethrow_exception(error);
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
		else if (test == "inputs")
			Inputs();
		else if (test == "flow")
			ExecutionFlow();
		else if (test == "rollback")
			Rollback();
		else if (test == "work_stealing")
			WorkStealing();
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
