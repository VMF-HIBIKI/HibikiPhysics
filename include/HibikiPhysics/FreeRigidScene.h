#pragma once

#include <HibikiPhysics/FreeRigidStep.h>
#include <HibikiPhysics/Scene.h>

namespace HibikiPhysics
{
// One dynamic body per World. The initial pose locates the world COM.
struct FreeRigidWorldConfig
{
	RigidBodyProperties mProperties;
	RigidBodyState		mInitialState;
	Vec3				mGravityWorld{};
	RigidNewtonConfig	mNewton{};
};

// Enable the desired components at compile time. Forces exclude gravity (N)
// and torques are about the COM (N m), both in world axes.
inline constexpr char FreeRigidForceX[] = "hibiki.free_rigid.force_x";
inline constexpr char FreeRigidForceY[] = "hibiki.free_rigid.force_y";
inline constexpr char FreeRigidForceZ[] = "hibiki.free_rigid.force_z";
inline constexpr char FreeRigidTorqueX[] = "hibiki.free_rigid.torque_x";
inline constexpr char FreeRigidTorqueY[] = "hibiki.free_rigid.torque_y";
inline constexpr char FreeRigidTorqueZ[] = "hibiki.free_rigid.torque_z";

// Snapshots the rows in WorldIndex order and registers the rigid step flow.
[[nodiscard]] SceneRuntime	 CompileFreeRigidScene(std::span<const FreeRigidWorldConfig> inWorlds, const RuntimeConfig &inRuntime = {}, CapabilityConfig inCapabilities = DefaultSceneCapabilities());
[[nodiscard]] RigidBodyState ReadFreeRigidState(const SceneRuntime &inScene, WorldIndex inWorld);
} // namespace HibikiPhysics
