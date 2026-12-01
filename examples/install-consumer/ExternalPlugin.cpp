#include <HibikiPhysics/Scene.h>
#include <iostream>

namespace
{
using namespace HibikiPhysics;

CapabilityRegistration CounterPlugin(const CapabilitySlot<const StepOperation> &inSlot)
{
	return inSlot.Factory("example.counter.v1", []
						  {
		auto operation = MakeStepOperation<int>(
			"example.counter", {{"example.fail", 0.0, 1.0}},
			[](WorldIndex, const CompiledModel &, const CompiledWorldParameters &) { return 0; },
			[](const int &inHistory) { return inHistory; },
			[](int &ioHistory, StepContext &ioStep) -> StepOutcome
			{
				++ioHistory;
				if (ioStep.Input("example.fail").value_or(0.0) == 1.0 && ioHistory == 2)
					return StepFailure{"limit", "counter reached the requested limit"};
				return std::nullopt;
			});
		return std::make_unique<StepOperation>(std::move(operation)); });
}
} // namespace

int main(int argc, char **argv)
{
	using namespace HibikiPhysics;
	if (argc != 2)
		return 2;
	const std::string_view mode(argv[1]);
	if (mode != "stop" && mode != "continue")
		return 2;

	SceneConfig config;
	config.mWorlds.resize(2);
	const CapabilitySlot<const StepOperation> counter("example.counter");
	config.mCapabilities.Add(CounterPlugin(counter));
	config.mCapabilities.Add(ReferenceStepFlowPlugin());
	config.mCapabilities.Replace(StepFlowSlot().Factory(
		"example.two_updates",
		[](const StepOperation &inCounter)
		{
			return std::make_unique<StepFlow>(StepFlow{
				{std::cref(ReferencePointOperation()), std::cref(inCounter)},
				[](StepCalls &ioCalls)
				{
					if (ioCalls.Run(1) && ioCalls.Run(0))
						ioCalls.Run(1);
				}});
		},
		counter));
	auto scene = CompileRuntimeScene(config, {{"example.fail"}});
	if (scene.SubmitInput(0, "example.fail", 1.0).mError)
		return 1;

	const auto				reports = scene.AdvanceAllWithReport(StepBy{0.5});
	std::vector<WorldIndex> next;
	for (const auto &report : reports)
	{
		const auto &result = report.mAdvance;
		if (result.mStatus == AdvanceStatus::Accepted && !report.mError)
		{
			next.push_back(result.mWorld);
			continue;
		}
		if (result.mWorld != 0 || result.mStatus != AdvanceStatus::Rejected || result.mReason != AdvanceReason::None ||
			!report.mError || report.mError->mWorld != 0 || report.mError->mBoundaryTime != 0.0 ||
			report.mError->mAcceptedSteps != 0 || report.mError->mSource != "example.counter" ||
			report.mError->mCode != "limit" || report.mError->mMessage.empty())
			return 1;
		std::cout << "World " << result.mWorld << " at t=" << report.mError->mBoundaryTime
				  << " rejected the step: " << report.mError->mMessage << '\n';
	}

	const auto atBoundary = [&](WorldIndex inWorld, double inTime, int inHistory)
	{
		const auto state = scene.ReadState(inWorld);
		return state.mTime == inTime && state.mPositions.front().mX == inTime &&
			   std::any_cast<int>(scene.ReadOperationState(inWorld, "example.counter")) == inHistory;
	};
	if (reports.size() != 2 || next != std::vector<WorldIndex>{1} ||
		!atBoundary(0, 0.0, 0) || !atBoundary(1, 0.5, 2))
		return 1;
	if (mode == "stop")
		return 0;

	const auto continued = scene.AdvanceBatchWithReport(next, StepBy{0.5});
	return continued.size() == 1 && continued.front().mAdvance.mWorld == 1 &&
				   continued.front().mAdvance.mStatus == AdvanceStatus::Accepted && !continued.front().mError &&
				   atBoundary(0, 0.0, 0) && atBoundary(1, 1.0, 4)
			   ? 0
			   : 1;
}
