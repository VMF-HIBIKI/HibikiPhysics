#include <HibikiPhysics/Scene.h>
#include <array>

int main()
{
	using namespace HibikiPhysics;
	SceneConfig config;
	config.mWorlds.push_back(WorldConfig{WorldParameters{2.0}, {Vec3{10, 0, 0}}});
	config.mCapabilities.Replace(StaticBatchSchedulerPlugin(2));

	auto	   scene = CompileScene(config);
	const auto results = scene.AdvanceBatch(std::array<WorldIndex, 2>{1, 0}, StepBy{0.5});
	const auto first = scene.ReadState(0);
	const auto second = scene.ReadState(1);
	if (&scene.GetModel(0) != &scene.GetModel(1) || scene.GetParameters(0).mVelocities.front().mX != 1.0 ||
		scene.GetParameters(1).mVelocities.front().mX != 2.0 || results.size() != 2 ||
		results[0].mWorld != 1 || results[1].mWorld != 0 || results[0].mStatus != AdvanceStatus::Accepted ||
		results[1].mStatus != AdvanceStatus::Accepted || first.mPositions.front().mX != 0.5 || second.mPositions.front().mX != 11.0)
		return 1;

	const auto next = scene.AdvanceBatch(std::array<WorldIndex, 1>{1}, AdvanceTo{1.0});
	return next.front().mStatus == AdvanceStatus::Accepted && scene.ReadState(0).mTime == 0.5 &&
				   scene.ReadState(0).mPositions.front().mX == 0.5 && scene.ReadState(1).mTime == 1.0 &&
				   scene.ReadState(1).mPositions.front().mX == 12.0
			   ? 0
			   : 1;
}
