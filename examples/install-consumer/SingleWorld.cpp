#include <HibikiPhysics/Scene.h>

int main()
{
	using namespace HibikiPhysics;
	SceneConfig config;
	auto		scene = CompileScene(config);
	const auto	result = scene.Advance(0, StepBy{0.5});
	const auto	state = scene.ReadState(0);
	const auto	position = state.mPositions.front();
	return scene.GetWorldCount() == 1 &&
				   result.mWorld == 0 && result.mStatus == AdvanceStatus::Accepted && result.mReason == AdvanceReason::None &&
				   result.mCommittedTime == 0.5 && result.mAcceptedSteps == 1 && state.mTime == 0.5 && state.mAcceptedSteps == 1 &&
				   position.mX == 0.5 && position.mY == 0.0 && position.mZ == 0.0
			   ? 0
			   : 1;
}
