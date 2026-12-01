#include <HibikiPhysics/FreeRigidScene.h>
#include <array>
#include <cmath>

int main()
{
	using namespace HibikiPhysics;
	const std::array worlds{
		FreeRigidWorldConfig{{2, {}, Mat3::Identity()}, RigidBodyState::FromWorldKinematics({}, {}, {}), {0, -9.81, 0}},
		FreeRigidWorldConfig{{3, {}, Mat3::Diagonal({1, 1.5, 2})}, RigidBodyState::FromWorldKinematics({{1, 0, 0}, {}}, {0, 1, 0}, {0, 0, 0.5})}};
	auto scene = CompileFreeRigidScene(worlds, RuntimeConfig{{FreeRigidForceX, FreeRigidTorqueZ}});
	if (scene.SubmitInput(1, FreeRigidForceX, 6).mError || scene.SubmitInput(1, FreeRigidTorqueZ, 0.1).mError)
		return 1;
	for (const auto &report : scene.AdvanceAllWithReport(StepBy{1.0 / 64}))
		if (report.mAdvance.mStatus != AdvanceStatus::Accepted)
			return 1;
	return std::abs(ReadFreeRigidState(scene, 1).GetLinearVelocityWorld().mX - 2.0 / 64) <= 1e-15 ? 0 : 1;
}
