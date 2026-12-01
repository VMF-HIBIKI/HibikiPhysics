#include <HibikiPhysics/Scene.h>
#include <array>

int main()
{
	using namespace HibikiPhysics;
	SceneConfig config;
	config.mWorlds.resize(2);
	config.mCapabilities.Add(ReferenceStepFlowPlugin());
	auto scene = CompileSnapshotScene(config, {{"hibiki.reference_motion_scale"}});
	if (scene.SubmitInput(0, "hibiki.reference_motion_scale", 2.0).mError)
		return 1;

	const std::array<WorldIndex, 2> selection{1, 0};
	const auto						bytes = scene.CaptureSnapshotBatch(selection);
	const auto						advanced = scene.AdvanceAll(StepBy{0.5});
	if (advanced[0].mStatus != AdvanceStatus::Accepted || advanced[1].mStatus != AdvanceStatus::Accepted)
		return 1;

	scene.Reset(0);
	scene.RestoreSnapshot(0, bytes);
	const auto replay = scene.Advance(0, StepBy{0.5});
	return replay.mStatus == AdvanceStatus::Accepted &&
				   scene.ReadState(0).mPositions.front().mX == 1.0 &&
				   scene.ReadState(1).mTime == 0.5
			   ? 0
			   : 1;
}
