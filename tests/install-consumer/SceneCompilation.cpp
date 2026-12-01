#include <HibikiPhysics/Scene.h>
#include <algorithm>
#include <array>
#include <future>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <source_location>
#include <type_traits>

namespace
{
using namespace HibikiPhysics;

void Check(bool inCondition, const std::source_location &inLocation = std::source_location::current())
{
	if (!inCondition)
		throw std::runtime_error("Check failed at line " + std::to_string(inLocation.line()));
}

template <class Exception, class Action>
void ExpectError(Action inAction, std::initializer_list<std::string_view> inFragments, const std::source_location &inLocation = std::source_location::current())
{
	try
	{
		inAction();
	}
	catch (const Exception &error)
	{
		const std::string_view message(error.what());
		if (!std::ranges::all_of(inFragments, [&](auto fragment)
								 { return message.find(fragment) != std::string_view::npos; }))
			throw std::runtime_error("Unexpected diagnostic at line " + std::to_string(inLocation.line()) + ": " + error.what());
		return;
	}
	throw std::runtime_error("Missing exception at line " + std::to_string(inLocation.line()));
}

bool IsPoint(Vec3 inPoint, double inX, double inY, double inZ)
{
	return inPoint.mX == inX && inPoint.mY == inY && inPoint.mZ == inZ;
}

SceneConfig TwoWorlds()
{
	SceneConfig config;
	config.mModel.mReferenceVelocities = {{2, -4, 6}, {-2, 0, 4}};
	config.mWorlds = {{{0.0}, {{1, 2, 3}, {4, 5, 6}}}, {{-0.5}, {{7, 8, 9}, {10, 11, 12}}}};
	return config;
}

void Compilation()
{
	const auto scene = CompileScene(TwoWorlds());
	Check(scene.GetWorldCount() == 2);
	const auto &reference = scene.GetModel(0).mReferenceVelocities;
	Check(reference.size() == 2 && IsPoint(reference[0], 2, -4, 6) && IsPoint(reference[1], -2, 0, 4));
	const auto &first = scene.GetParameters(0);
	const auto &second = scene.GetParameters(1);
	Check(first.mVelocityScale == 0 && first.mVelocities.size() == 2 &&
		  IsPoint(first.mVelocities[0], 0, 0, 0) && IsPoint(first.mVelocities[1], 0, 0, 0));
	Check(second.mVelocityScale == -0.5 && second.mVelocities.size() == 2 &&
		  IsPoint(second.mVelocities[0], -1, 2, -3) && IsPoint(second.mVelocities[1], 1, 0, -2));
	const auto firstState = scene.ReadState(0);
	const auto secondState = scene.ReadState(1);
	Check(firstState.mPositions.size() == 2 && IsPoint(firstState.mPositions[0], 1, 2, 3) && IsPoint(firstState.mPositions[1], 4, 5, 6));
	Check(secondState.mPositions.size() == 2 && IsPoint(secondState.mPositions[0], 7, 8, 9) && IsPoint(secondState.mPositions[1], 10, 11, 12));
	Check(firstState.mTime == 0 && firstState.mAcceptedSteps == 0 && secondState.mTime == 0 && secondState.mAcceptedSteps == 0);

	int			factoryCalls = 0;
	SceneConfig valid = TwoWorlds();
	valid.mPlugins.push_back({"test.never", "probe", [&](const auto &, auto) -> std::unique_ptr<Plugin>
							  { ++factoryCalls; return {}; }});
	const auto checkInvalid = [&](auto mutate, std::string_view field)
	{
		auto config = valid;
		mutate(config);
		ExpectError<std::invalid_argument>([&]
										   { (void)CompileScene(config); }, {field});
	};
	const auto infinity = std::numeric_limits<double>::infinity();
	const auto nan = std::numeric_limits<double>::quiet_NaN();
	const auto maximum = std::numeric_limits<double>::max();
	checkInvalid([](auto &c)
				 { c.mModel.mReferenceVelocities.clear(); }, "mModel.mReferenceVelocities");
	checkInvalid([](auto &c)
				 { c.mWorlds.clear(); }, "mWorlds");
	checkInvalid([](auto &c)
				 { c.mWorlds[1].mInitialPositions.pop_back(); }, "mWorlds[1].mInitialPositions");
	checkInvalid([](auto &c)
				 { c.mPlugins[0].mSlot.clear(); }, "mPlugins[0].mSlot");
	checkInvalid([](auto &c)
				 { c.mPlugins[0].mImplementation.clear(); }, "mPlugins[0].mImplementation");
	checkInvalid([](auto &c)
				 { c.mPlugins[0].mCreate = {}; }, "mPlugins[0].mCreate");
	checkInvalid([&](auto &c)
				 { c.mModel.mReferenceVelocities[1].mY = nan; }, "mReferenceVelocities[1]");
	checkInvalid([&](auto &c)
				 { c.mWorlds[1].mInitialPositions[1].mZ = infinity; }, "mWorlds[1].mInitialPositions[1]");
	checkInvalid([&](auto &c)
				 { c.mWorlds[1].mParameters.mVelocityScale = infinity; }, "mWorlds[1].mParameters.mVelocityScale");
	checkInvalid([&](auto &c)
				 { c.mModel.mReferenceVelocities[1].mZ = maximum; c.mWorlds[1].mParameters.mVelocityScale = 2.0; }, "mWorlds[1].mVelocities[1]");
	Check(factoryCalls == 0);
}

enum class Failure
{
	None,
	Provider,
	Mount,
	SelfCheck
};

struct Trace
{
	std::array<std::string_view, 24> mEvents{};
	std::size_t						 mSize = 0;
	int								 mProviders = 0;
	int								 mShells = 0;
	int								 mRegistrations = 0;
	bool							 mValid = true;

	void Add(std::string_view inEvent) noexcept
	{
		if (mSize == mEvents.size())
			mValid = false;
		else
			mEvents[mSize++] = inEvent;
	}
	void CheckEvents(std::initializer_list<std::string_view> inExpected) const
	{
		Check(mValid && std::ranges::equal(std::span(mEvents).first(mSize), inExpected));
	}
	void CheckReleased() const
	{
		Check(mValid && mProviders == 0 && mShells == 0 && mRegistrations == 0);
	}
};

struct Service
{
	Trace &mTrace;
	int	   mValue;

	Service(Trace &ioTrace, int inValue) : mTrace(ioTrace), mValue(inValue)
	{
		++mTrace.mProviders;
		mTrace.Add("provider+");
	}
	~Service()
	{
		mTrace.mValid &= mTrace.mRegistrations == 0;
		--mTrace.mProviders;
		mTrace.Add("provider-");
	}
};

const CapabilitySlot<Service>		ServiceSlot("test.shared");
const CapabilitySlot<const Service> ReadOnlyServiceSlot("test.shared");
const CapabilitySlot<const Plugin>	ASlot("test.a");
const CapabilitySlot<const Plugin>	BSlot("test.b");

struct Registration
{
	Service	   &mService;
	const bool &mMounted;
	bool		mB;

	Registration(Service &ioService, const bool &inMounted, bool inB) : mService(ioService), mMounted(inMounted), mB(inB)
	{
		++mService.mTrace.mRegistrations;
		mService.mTrace.Add(mB ? "B reg+" : "A reg+");
	}
	~Registration()
	{
		auto &trace = mService.mTrace;
		trace.mValid &= mMounted && trace.mProviders == 1;
		--trace.mRegistrations;
		trace.Add(mB ? "B reg-" : "A reg-");
	}
};

class SceneProbe final : public Plugin
{
  public:
	SceneProbe(Trace &ioTrace, const CompiledModel &inModel, std::span<const CompiledWorldParameters> inParameters,
			   int inValue, bool inB, bool inCycle, Failure inFailure)
		: mTrace(ioTrace), mModel(inModel), mParameters(inParameters), mValue(inValue), mB(inB), mCycle(inCycle), mFailure(inFailure)
	{
		++mTrace.mShells;
		mTrace.Add(mB ? "B+" : "A+");
	}

	~SceneProbe() override
	{
		mTrace.mValid &= mModel.mReferenceVelocities.size() == 1 && mParameters.size() > 0;
		--mTrace.mShells;
		mTrace.Add(mB ? "B-" : "A-");
	}

	void Declare(Dependencies &outDependencies) const override
	{
		mTrace.Add(mB ? "B declare" : "A declare");
		if (mB)
			ASlot.Declare(outDependencies);
		else if (mCycle)
			BSlot.Declare(outDependencies);
		ServiceSlot.Declare(outDependencies);
	}

  private:
	void OnMount(PluginContext &ioContext) override
	{
		mTrace.Add(mB ? "B mount" : "A mount");
		auto &service = ServiceSlot.Get(ioContext);
		Check(service.mValue == mValue && &service.mTrace == &mTrace);
		if (mB)
		{
			const auto &a = static_cast<const SceneProbe &>(ASlot.Get(ioContext));
			Check(a.mMounted && mTrace.mRegistrations == 1 && &a.mModel == &mModel && a.mParameters.data() == mParameters.data());
		}
		if (mB && mFailure == Failure::SelfCheck)
			throw std::runtime_error("test.b self-check");
		mMounted = true;
		ioContext.Keep(std::make_unique<Registration>(service, mMounted, mB));
		if (!mB && mFailure == Failure::Mount)
			throw std::runtime_error("test.a after Keep");
	}

	Trace									&mTrace;
	const CompiledModel						&mModel;
	std::span<const CompiledWorldParameters> mParameters;
	int										 mValue;
	bool									 mB;
	bool									 mCycle;
	Failure									 mFailure;
	bool									 mMounted = false;
};

SceneConfig ProbeConfig(Trace &ioTrace, Failure inFailure = Failure::None, bool inCycle = false, int inValue = 7)
{
	SceneConfig config;
	config.mCapabilities.Add(ServiceSlot.Factory("probe.service", [&ioTrace, inFailure, inValue]
												 {
		if (inFailure == Failure::Provider)
		{
			ioTrace.Add("provider failure");
			throw std::runtime_error("test.shared factory failure");
		}
		return std::make_unique<Service>(ioTrace, inValue); }));
	for (const bool b : {true, false})
	{
		config.mPlugins.push_back({b ? "test.b" : "test.a", b ? "probe.b" : "probe.a",
								   [&ioTrace, inValue, b, inCycle, inFailure](const auto &model, auto parameters)
								   { return std::make_unique<SceneProbe>(ioTrace, model, parameters, inValue, b, inCycle, inFailure); }});
	}
	return config;
}

void Capabilities()
{
	SceneConfig config;
	const auto	baseline = CompileScene(config);
	config.mCapabilities.Replace(StaticBatchSchedulerPlugin(2));
	ExpectError<std::invalid_argument>([&]
									   { config.mCapabilities.Replace(SequentialBatchSchedulerPlugin()); },
									   {"hibiki.batch_scheduler", "hibiki.static_batch", "hibiki.sequential_batch"});
	const auto replaced = CompileScene(config);
	const auto first = baseline.GetSelections();
	const auto second = replaced.GetSelections();
	Check(first.size() == 1 && first.front().mSlot == "hibiki.batch_scheduler" &&
		  first.front().mImplementation == "hibiki.sequential_batch" && !first.front().mReplaced);
	Check(second.size() == 1 && second.front().mSlot == first.front().mSlot &&
		  second.front().mImplementation == "hibiki.static_batch" && second.front().mReplaced);

	for (const auto mode : {"empty", "transitive", "type", "cycle", "duplicate", "null shell", "null provider"})
	{
		Trace				   trace;
		const std::string_view test(mode);
		auto				   altered = ProbeConfig(trace, Failure::None, test == "cycle");
		if (test == "empty")
			altered.mCapabilities = {};
		if (test == "transitive" || test == "type" || test == "null provider")
			altered.mCapabilities = DefaultSceneCapabilities();
		if (test == "type")
			altered.mCapabilities.Add(ReadOnlyServiceSlot.Factory("probe.read-only", [&]
																  { return std::make_unique<const Service>(trace, 7); }));
		if (test == "duplicate")
			altered.mPlugins[1].mSlot = altered.mPlugins[0].mSlot;
		if (test == "null shell")
			altered.mPlugins[1].mCreate = [](const auto &, auto)
			{ return std::unique_ptr<Plugin>{}; };
		if (test == "null provider")
			altered.mCapabilities.Add(ServiceSlot.Factory("probe.null", []
														  { return std::unique_ptr<Service>{}; }));

		const auto compile = [&]
		{ (void)CompileScene(altered); };
		if (test == "empty")
			ExpectError<std::invalid_argument>(compile, {"Missing plugin binding", "hibiki.batch_scheduler"});
		if (test == "transitive")
			ExpectError<std::invalid_argument>(compile, {"Missing plugin binding", "test.shared", "test.a"});
		if (test == "type")
			ExpectError<std::invalid_argument>(compile, {"Incompatible plugin binding type", "test.shared", "test.a"});
		if (test == "cycle")
			ExpectError<std::invalid_argument>(compile, {"Plugin dependency cycle", "test.b -> test.a -> test.b"});
		if (test == "duplicate")
			ExpectError<std::invalid_argument>(compile, {"Capability already registered", "test.b", "probe.b", "probe.a"});
		if (test == "null shell")
			ExpectError<std::runtime_error>(compile, {"Scene plugin factory returned null", "test.a", "probe.a"});
		if (test == "null provider")
			ExpectError<std::runtime_error>(compile, {"Provider factory returned null", "test.shared", "probe.null"});
		trace.CheckReleased();
		if (test == "null shell")
			trace.CheckEvents({"B+", "B declare", "B-"});
		else
			trace.CheckEvents({"B+", "B declare", "A+", "A declare", "A-", "B-"});
	}
}

static_assert(std::is_same_v<decltype(std::declval<const SceneRuntime &>().GetModel(0)), const CompiledModel &>);
static_assert(std::is_same_v<decltype(std::declval<const SceneRuntime &>().GetParameters(0)), const CompiledWorldParameters &>);
static_assert(!std::is_copy_constructible_v<SceneRuntime> && std::is_nothrow_move_constructible_v<SceneRuntime>);

void Immutability()
{
	auto scene = []
	{
		auto config = TwoWorlds();
		config.mCapabilities.Replace(StaticBatchSchedulerPlugin(2));
		config.mPlugins.push_back({"test.snapshot", "snapshot", [&](const auto &model, auto parameters)
								   {
			Check(IsPoint(model.mReferenceVelocities[0], 2, -4, 6) && parameters[1].mVelocityScale == -0.5);
			config.mWorlds.clear();
			config.mPlugins.clear();
			auto plugin = MakePlugin([] {});
			return std::make_unique<decltype(plugin)>(std::move(plugin)); }});
		auto runtime = CompileScene(config);
		config.mModel.mReferenceVelocities = {{99, 99, 99}};
		config.mCapabilities = {};
		return runtime;
	}();
	Check(scene.GetWorldCount() == 2 && IsPoint(scene.GetModel(1).mReferenceVelocities[0], 2, -4, 6));
	Check(scene.GetParameters(1).mVelocityScale == -0.5 && IsPoint(scene.GetParameters(1).mVelocities[0], -1, 2, -3));
	Check(scene.GetSelections().size() == 2 && scene.GetSelections()[0].mImplementation == "hibiki.static_batch" &&
		  scene.GetSelections()[1].mSlot == "test.snapshot");

	const auto before = scene.ReadState(1);
	ExpectError<std::logic_error>([&]
								  { scene.RequestModelChange(ModelConfig{scene.GetModel(1).mReferenceVelocities}); }, {"model", "SceneConfig", "recompile"});
	ExpectError<std::logic_error>([&]
								  { scene.RequestParameterChange(1, WorldParameters{-0.5}); }, {"parameters", "SceneConfig", "recompile"});
	ExpectError<std::out_of_range>([&]
								   { scene.RequestParameterChange(2, WorldParameters{}); }, {"2"});
	const auto after = scene.ReadState(1);
	Check(after.mTime == before.mTime && after.mAcceptedSteps == before.mAcceptedSteps &&
		  IsPoint(after.mPositions[0], 7, 8, 9) && IsPoint(after.mPositions[1], 10, 11, 12));
	Check(scene.Advance(1, StepBy{0.5}).mStatus == AdvanceStatus::Accepted);
	Check(IsPoint(scene.ReadState(1).mPositions[0], 6.5, 9, 7.5) && IsPoint(scene.ReadState(1).mPositions[1], 10.5, 11, 11));
	Check(IsPoint(before.mPositions[0], 7, 8, 9));
}

void Lifecycle()
{
	for (const auto failure : {Failure::None, Failure::Provider, Failure::Mount, Failure::SelfCheck})
	{
		Trace	   trace;
		const auto config = ProbeConfig(trace, failure);
		const auto compile = [&]
		{ (void)CompileScene(config); };
		switch (failure)
		{
		case Failure::None:
		{
			{
				const auto scene = CompileScene(config);
				const auto selections = scene.GetSelections();
				Check(selections.size() == 4 && selections[1].mSlot == "test.shared" && selections[2].mSlot == "test.a" && selections[3].mSlot == "test.b");
				Check(trace.mProviders == 1 && trace.mShells == 2 && trace.mRegistrations == 2);
			}
			trace.CheckEvents({"B+", "B declare", "A+", "A declare", "provider+", "A mount", "A reg+", "B mount", "B reg+",
							   "B reg-", "B-", "A reg-", "A-", "provider-"});
			break;
		}
		case Failure::Provider:
			ExpectError<std::runtime_error>(compile, {"test.shared factory failure"});
			trace.CheckEvents({"B+", "B declare", "A+", "A declare", "provider failure", "A-", "B-"});
			break;
		case Failure::Mount:
			ExpectError<std::runtime_error>(compile, {"test.a after Keep"});
			trace.CheckEvents({"B+", "B declare", "A+", "A declare", "provider+", "A mount", "A reg+", "A reg-", "A-", "provider-", "B-"});
			break;
		case Failure::SelfCheck:
			ExpectError<std::runtime_error>(compile, {"test.b self-check"});
			trace.CheckEvents({"B+", "B declare", "A+", "A declare", "provider+", "A mount", "A reg+", "B mount", "B-", "A reg-", "A-", "provider-"});
			break;
		}
		trace.CheckReleased();
	}
}

void Coexistence()
{
	Trace firstTrace;
	Trace secondTrace;
	auto  config = ProbeConfig(secondTrace, Failure::None, false, 13);
	config.mCapabilities.Replace(ServiceSlot.Factory("probe.second_service", [&]
													 { return std::make_unique<Service>(secondTrace, 13); }));
	config.mCapabilities.Replace(StaticBatchSchedulerPlugin(2));
	config.mWorlds[0] = {{3.0}, {{10, 0, 0}}};
	config.mWorlds.push_back({{-1.0}, {{20, 0, 0}}});
	{
		auto second = CompileScene(config);
		{
			auto first = CompileScene(ProbeConfig(firstTrace));
			Check(first.GetSelections()[1].mImplementation == "probe.service" && !first.GetSelections()[1].mReplaced);
			Check(second.GetSelections()[1].mImplementation == "probe.second_service" && second.GetSelections()[1].mReplaced);
			Check(&first.GetModel(0) != &second.GetModel(0));
			Check(first.Advance(0, StepBy{0.5}).mStatus == AdvanceStatus::Accepted);
			Check(second.Advance(0, StepBy{0.25}).mStatus == AdvanceStatus::Accepted);
			auto	   running = std::async(std::launch::async, [&]
											{ return first.AdvanceAll(AdvanceTo{1.0}); });
			const auto results = second.AdvanceAll(AdvanceTo{1.0});
			Check(running.get().front().mStatus == AdvanceStatus::Accepted);
			Check(results[0].mStatus == AdvanceStatus::Accepted && results[1].mStatus == AdvanceStatus::Accepted);
			Check(IsPoint(first.ReadState(0).mPositions[0], 1, 0, 0));
			Check(IsPoint(second.ReadState(0).mPositions[0], 13, 0, 0) && IsPoint(second.ReadState(1).mPositions[0], 19, 0, 0));
			Check(firstTrace.mRegistrations == 2 && secondTrace.mRegistrations == 2);
		}
		firstTrace.CheckReleased();
		firstTrace.CheckEvents({"B+", "B declare", "A+", "A declare", "provider+", "A mount", "A reg+", "B mount", "B reg+",
								"B reg-", "B-", "A reg-", "A-", "provider-"});
		secondTrace.CheckEvents({"B+", "B declare", "A+", "A declare", "provider+", "A mount", "A reg+", "B mount", "B reg+"});
		Check(secondTrace.mRegistrations == 2 && second.Advance(0, StepBy{0.5}).mStatus == AdvanceStatus::Accepted);
		Check(IsPoint(second.ReadState(0).mPositions[0], 14.5, 0, 0) && IsPoint(second.ReadState(1).mPositions[0], 19, 0, 0));
	}
	secondTrace.CheckReleased();
}

StepOperation MakeLayoutOperation(std::string inName, std::vector<ScalarInput> inInputs)
{
	return MakeStepOperation<int>(
		std::move(inName), std::move(inInputs),
		[](WorldIndex, const CompiledModel &, const CompiledWorldParameters &)
		{ return 0; },
		[](const int &inValue)
		{ return inValue; },
		[](int &, StepContext &) -> StepOutcome
		{ return std::nullopt; });
}

struct LayoutState
{
	const Service &mService;

	explicit LayoutState(const Service &inService) : mService(inService)
	{
		++mService.mTrace.mRegistrations;
		mService.mTrace.Add("state+");
	}
	~LayoutState()
	{
		mService.mTrace.mValid &= mService.mTrace.mProviders == 1;
		--mService.mTrace.mRegistrations;
		mService.mTrace.Add("state-");
	}
};

struct CopyOnlyState
{
	explicit CopyOnlyState(int inValue) : mValue(inValue) {}
	CopyOnlyState(const CopyOnlyState &) = default;
	CopyOnlyState(CopyOnlyState &&) = delete;

	const CopyOnlyState &Clone() const { return *this; }
	std::nullopt_t		 Update(StepContext &)
	{
		++mValue;
		return std::nullopt;
	}

	int mValue;
};

void CheckFlowInitialization()
{
	const CapabilitySlot<const StepOperation> operationSlot("layout.operation");
	for (const auto failAt : std::array<WorldIndex, 4>{0, 1, 2, 3})
	{
		Trace trace;
		auto  config = SceneConfig{};
		config.mWorlds.resize(3);
		config.mCapabilities.Add(ServiceSlot.Factory("layout.service", [&]
													 { return std::make_unique<Service>(trace, 17); }));
		config.mCapabilities.Add(operationSlot.Factory(
			"layout.operation.v1",
			[failAt](const Service &inService)
			{
				auto operation = MakeStepOperation<std::shared_ptr<LayoutState>>(
					"layout.tracked", {},
					[&inService, failAt](WorldIndex inWorld, const CompiledModel &, const CompiledWorldParameters &)
					{
						inService.mTrace.Add("init");
						if (inWorld == failAt)
							throw std::runtime_error("layout init failed at World " + std::to_string(inWorld));
						return std::make_shared<LayoutState>(inService);
					},
					[](const std::shared_ptr<LayoutState> &inState)
					{ return std::make_shared<LayoutState>(inState->mService); },
					[](std::shared_ptr<LayoutState> &, StepContext &) -> StepOutcome
					{ return std::nullopt; });
				return std::make_unique<StepOperation>(std::move(operation));
			},
			ServiceSlot));
		config.mCapabilities.Add(StepFlowSlot().Factory(
			"layout.flow",
			[](const StepOperation &inOperation)
			{
				return std::make_unique<StepFlow>(StepFlow{{std::cref(inOperation)}, [](StepCalls &) {}});
			},
			operationSlot));

		const auto compile = [&]
		{ return CompileRuntimeScene(config, {}); };
		if (failAt == config.mWorlds.size())
		{
			auto scene = compile();
			Check(scene.GetWorldCount() == 3 && trace.mProviders == 1 && trace.mRegistrations == 3);
			Check(scene.AdvanceWithReport(0, StepBy{0.5}).mAdvance.mStatus == AdvanceStatus::Accepted);
			Check(scene.ReadState(0).mTime == 0.5 && scene.ReadState(0).mPositions.front().mX == 0.0);
		}
		else
		{
			ExpectError<std::runtime_error>(compile, {"layout init failed at World ", std::to_string(failAt)});
			std::vector<std::string_view> events{"provider+"};
			for (WorldIndex i = 0; i < failAt; ++i)
				events.insert(events.end(), {"init", "state+"});
			events.push_back("init");
			events.insert(events.end(), failAt, "state-");
			events.push_back("provider-");
			Check(std::ranges::equal(std::span(trace.mEvents).first(trace.mSize), events));
		}
		trace.CheckReleased();
		Check(trace.mEvents[trace.mSize - 1] == "provider-");
	}
}

void FlowLayout()
{
	static_assert(!std::is_copy_constructible_v<StepContext> && !std::is_move_constructible_v<StepContext>);
	static_assert(!std::is_copy_constructible_v<StepCalls> && !std::is_move_constructible_v<StepCalls>);
	ExpectError<std::invalid_argument>([]
									   { return CompileRuntimeScene(SceneConfig{}, {}); }, {"hibiki.step_flow"});

	const auto init = [](WorldIndex, const CompiledModel &, const CompiledWorldParameters &)
	{ return 0; };
	const auto clone = [](const int &inState)
	{ return inState; };
	const auto update = [](int &, StepContext &) -> StepOutcome
	{ return std::nullopt; };
	const std::function<int(WorldIndex, const CompiledModel &, const CompiledWorldParameters &)> emptyInit;
	const decltype(+clone)																		 emptyClone = nullptr;
	const std::function<StepOutcome(int &, StepContext &)>										 emptyUpdate;
	ExpectError<std::invalid_argument>([&]
									   { return MakeStepOperation<int>("layout.empty_init", {}, emptyInit, clone, update); }, {"layout.empty_init", "empty callback"});
	ExpectError<std::invalid_argument>([&]
									   { return MakeStepOperation<int>("layout.empty_clone", {}, init, emptyClone, update); }, {"layout.empty_clone", "empty callback"});
	ExpectError<std::invalid_argument>([&]
									   { return MakeStepOperation<int>("layout.empty_update", {}, init, clone, emptyUpdate); }, {"layout.empty_update", "empty callback"});

	const auto checkInvalid = [](StepFlow inFlow, RuntimeConfig inRuntime, std::initializer_list<std::string_view> inFragments)
	{
		Trace		trace;
		SceneConfig config;
		config.mCapabilities.Add(ServiceSlot.Factory("layout.service", [&]
													 { return std::make_unique<Service>(trace, 17); }));
		config.mCapabilities.Add(StepFlowSlot().Factory(
			"layout.invalid", [&inFlow](const Service &)
			{ return std::make_unique<StepFlow>(inFlow); }, ServiceSlot));
		ExpectError<std::invalid_argument>([&]
										   { return CompileRuntimeScene(config, inRuntime); }, inFragments);
		trace.CheckEvents({"provider+", "provider-"});
		trace.CheckReleased();
	};
	const auto run = [](StepCalls &ioCalls)
	{ ioCalls.Run(0); };
	const auto valid = MakeLayoutOperation("layout.first", {{"layout.channel", 1.0, 1.0}});
	checkInvalid({{std::cref(valid)}, {}}, {}, {"mExecute"});
	const auto empty = MakeLayoutOperation("", {});
	checkInvalid({{std::cref(empty)}, run}, {}, {"operation", "mName"});
	const auto sameName = MakeLayoutOperation("layout.first", {});
	checkInvalid({{std::cref(valid), std::cref(sameName)}, run}, {}, {"Duplicate", "layout.first"});
	checkInvalid({{std::cref(valid), std::cref(valid)}, run}, {}, {"Duplicate", "layout.first"});
	const auto emptyChannel = MakeLayoutOperation("layout.empty_channel", {{"", 0.0, 1.0}});
	checkInvalid({{std::cref(emptyChannel)}, run}, {}, {"Input mName", "layout.empty_channel"});
	const auto sameChannel = MakeLayoutOperation("layout.second", {{"layout.channel", 0.0, 1.0}});
	checkInvalid({{std::cref(valid), std::cref(sameChannel)}, run}, {}, {"Duplicate", "layout.channel"});
	const auto repeatedChannel = MakeLayoutOperation("layout.repeated", {{"layout.channel", 0.0, 1.0}, {"layout.channel", 0.0, 1.0}});
	checkInvalid({{std::cref(repeatedChannel)}, run}, {}, {"Duplicate", "layout.channel"});
	const auto infinity = std::numeric_limits<double>::infinity();
	const auto nan = std::numeric_limits<double>::quiet_NaN();
	for (const auto &input : {ScalarInput{"layout.min", -infinity, 1.0}, ScalarInput{"layout.max", 0.0, nan}, ScalarInput{"layout.order", 1.0, 0.0}})
	{
		const auto invalid = MakeLayoutOperation("layout.bounds", {input});
		checkInvalid({{std::cref(invalid)}, run}, {}, {"interval", input.mName});
	}
	checkInvalid({{std::cref(valid)}, run}, {{"layout.channel", "layout.channel"}}, {"Duplicate enabled", "layout.channel"});
	checkInvalid({{std::cref(valid)}, run}, {{"layout.missing"}}, {"declaration", "layout.missing"});

	StepFlow borrowed{{std::cref(valid)}, run};
	auto	 scene = [&]
	{
		SceneConfig	  config;
		RuntimeConfig runtime{{"layout.channel"}};
		config.mCapabilities.Add(StepFlowSlot().Factory("layout.snapshot", [&]
														{
			runtime.mEnabledInputs.clear();
			config.mWorlds.clear();
			return std::make_unique<StepFlow>(borrowed); }));
		return CompileRuntimeScene(config, runtime);
	}();
	SceneConfig external;
	external.mCapabilities.Add(StepFlowSlot().Borrow("layout.borrowed", borrowed));
	auto frozen = CompileRuntimeScene(external, {{"layout.channel"}});
	borrowed.mOperations.clear();
	borrowed.mExecute = {};
	Check(!frozen.SubmitInput(0, "layout.channel", 1.0).mError);
	Check(frozen.AdvanceWithReport(0, StepBy{0.5}).mAdvance.mStatus == AdvanceStatus::Accepted);
	Check(scene.GetWorldCount() == 1 && !scene.SubmitInput(0, "layout.channel", 1.0).mError);
	Check(scene.SubmitInput(0, "layout.channel", 0.0).mError->mCode == "input.out_of_range");
	Check(scene.AdvanceWithReport(0, StepBy{0.5}).mAdvance.mStatus == AdvanceStatus::Accepted);

	const decltype(&CopyOnlyState::Clone)  emptyMemberClone = nullptr;
	const decltype(&CopyOnlyState::Update) emptyMemberUpdate = nullptr;
	ExpectError<std::invalid_argument>([&]
									   { return MakeStepOperation<CopyOnlyState>("layout.empty_member_clone", {}, init, emptyMemberClone, &CopyOnlyState::Update); },
									   {"layout.empty_member_clone", "empty callback"});
	ExpectError<std::invalid_argument>([&]
									   { return MakeStepOperation<CopyOnlyState>("layout.empty_member_update", {}, init, &CopyOnlyState::Clone, emptyMemberUpdate); },
									   {"layout.empty_member_update", "empty callback"});

	const auto	copyOnly = MakeStepOperation<CopyOnlyState>("layout.copy_only", {}, init, &CopyOnlyState::Clone, &CopyOnlyState::Update);
	StepFlow	copyOnlyFlow{{std::cref(copyOnly)}, run};
	SceneConfig copyOnlyConfig;
	copyOnlyConfig.mCapabilities.Add(StepFlowSlot().Borrow("layout.copy_only_flow", copyOnlyFlow));
	auto copyOnlyScene = CompileRuntimeScene(copyOnlyConfig, {});
	Check(copyOnlyScene.Advance(0, StepBy{0.5}).mStatus == AdvanceStatus::Accepted);
	const auto state = copyOnlyScene.ReadOperationState(0, "layout.copy_only");
	Check(std::any_cast<const CopyOnlyState &>(state).mValue == 1);

	CheckFlowInitialization();
}
} // namespace

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	const std::string_view test(argv[1]);
	try
	{
		if (test == "compile")
			Compilation();
		else if (test == "capabilities")
			Capabilities();
		else if (test == "immutability")
			Immutability();
		else if (test == "lifecycle")
			Lifecycle();
		else if (test == "coexistence")
			Coexistence();
		else if (test == "flow_layout")
			FlowLayout();
		else
			return 2;
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << "scene." << test << ": " << error.what() << '\n';
		return 1;
	}
}
