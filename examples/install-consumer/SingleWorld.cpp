#include <HibikiPhysics/Scene.h>

int main()
{
	using namespace HibikiPhysics;
	SceneConfig config;
	config.mCapabilities.Add(ReferenceStepFlowPlugin());
	auto	   scene = CompileRuntimeScene(config, {{"hibiki.reference_motion_scale"}});
	const auto result = scene.Advance(0, StepBy{0.5});
	const auto state = scene.ReadState(0);
	const auto position = state.mPositions.front();
	if (scene.GetWorldCount() != 1 || result.mWorld != 0 ||
		result.mStatus != AdvanceStatus::Accepted || result.mReason != AdvanceReason::None ||
		result.mCommittedTime != 0.5 || result.mAcceptedSteps != 1 || state.mTime != 0.5 || state.mAcceptedSteps != 1 ||
		position.mX != 0.5 || position.mY != 0.0 || position.mZ != 0.0)
		return 1;

	const auto input = scene.SubmitInput(0, "hibiki.reference_motion_scale", 2.0);
	if (input.mError || scene.ReadState(0).mPositions.front().mX != 0.5)
		return 1;
	const auto scaled = scene.AdvanceWithReport(0, StepBy{0.5});
	if (scaled.mError || scaled.mAdvance.mStatus != AdvanceStatus::Accepted ||
		scaled.mAdvance.mCommittedTime != 1.0 || scene.ReadState(0).mPositions.front().mX != 1.5)
		return 1;
	const auto next = scene.AdvanceWithReport(0, StepBy{0.5});
	return !next.mError && next.mAdvance.mStatus == AdvanceStatus::Accepted && next.mAdvance.mCommittedTime == 1.5 &&
				   scene.ReadState(0).mPositions.front().mX == 2.0
			   ? 0
			   : 1;
}
