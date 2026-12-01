#pragma once

#include <HibikiPhysics/StepFlow.h>
#include <HibikiPhysics/Snapshot.h>
#include <HibikiPhysics/BatchScheduler.h>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace HibikiPhysics
{
struct ModelConfig
{
	std::vector<Vec3> mReferenceVelocities{Vec3{1, 0, 0}};
};

struct WorldParameters
{
	double mVelocityScale = 1.0;
};

struct WorldConfig
{
	WorldParameters	  mParameters;
	std::vector<Vec3> mInitialPositions{Vec3{}};
};

// The factory creates a declaration shell. Perform dependency-backed work and
// transfer registrations to the scope in Plugin::OnMount.
using ScenePluginFactory = std::function<std::unique_ptr<Plugin>(const CompiledModel &, std::span<const CompiledWorldParameters>)>;

struct ScenePluginConfig
{
	std::string		   mSlot;
	std::string		   mImplementation;
	ScenePluginFactory mCreate;
};

[[nodiscard]] CapabilityConfig DefaultSceneCapabilities();

struct SceneConfig
{
	ModelConfig					   mModel;
	std::vector<WorldConfig>	   mWorlds{WorldConfig{}};
	CapabilityConfig			   mCapabilities = DefaultSceneCapabilities();
	std::vector<ScenePluginConfig> mPlugins;
};

[[nodiscard]] SceneRuntime CompileScene(const SceneConfig &inConfig);

struct RuntimeConfig
{
	std::vector<std::string> mEnabledInputs;
};

[[nodiscard]] SceneRuntime CompileRuntimeScene(const SceneConfig &inConfig, const RuntimeConfig &inRuntime);
[[nodiscard]] SceneRuntime CompileSnapshotScene(const SceneConfig &inConfig, const RuntimeConfig &inRuntime, const SnapshotOptions &inOptions = {});
} // namespace HibikiPhysics
