#include <HibikiPhysics/Scene.h>
#include <HibikiPhysics/DomainRandomizationProtocol.h>
#include "../world/SceneRuntimeInternal.h"

namespace HibikiPhysics
{
namespace detail
{
class SceneMountAdapter
{
  public:
	struct Shell
	{
		std::unique_ptr<Plugin> mPlugin;
		Dependencies			mDependencies;
	};

	static CapabilityRegistration Register(const ScenePluginConfig &inSpec, Shell &ioShell)
	{
		auto bind = [shell = &ioShell](PluginContext &ioContext) -> std::any
		{
			const auto &dependencies = shell->mDependencies;
			auto	   &plugin = *shell->mPlugin;
			ioContext.Keep(std::move(shell->mPlugin));
			plugin.MountDeclared(ioContext, dependencies);
			return std::cref(plugin);
		};
		CapabilityRegistration registration(inSpec.mSlot, inSpec.mImplementation, typeid(std::reference_wrapper<const Plugin>), std::move(bind));
		registration.mDependencies = ioShell.mDependencies;
		return registration;
	}
};
} // namespace detail

namespace
{
void ValidateStructure(const SceneConfig &inConfig)
{
	const auto pointCount = inConfig.mModel.mReferenceVelocities.size();
	if (pointCount == 0)
		throw std::invalid_argument("mModel.mReferenceVelocities must contain at least one point");
	if (inConfig.mWorlds.empty())
		throw std::invalid_argument("mWorlds must contain at least one World");
	for (WorldIndex i = 0; i < inConfig.mWorlds.size(); ++i)
	{
		if (inConfig.mWorlds[i].mInitialPositions.size() != pointCount)
			throw std::invalid_argument("mWorlds[" + std::to_string(i) + "].mInitialPositions must match the model point count");
	}
	for (std::size_t i = 0; i < inConfig.mPlugins.size(); ++i)
	{
		const auto &spec = inConfig.mPlugins[i];
		const auto	prefix = "mPlugins[" + std::to_string(i) + "].";
		if (spec.mSlot.empty())
			throw std::invalid_argument(prefix + "mSlot must not be empty");
		if (spec.mImplementation.empty())
			throw std::invalid_argument(prefix + "mImplementation must not be empty");
		if (!spec.mCreate)
			throw std::invalid_argument(prefix + "mCreate must be set");
	}
}

std::vector<CompiledWorldParameters> CompileReferencePoints(const SceneConfig &inConfig)
{
	const auto &reference = inConfig.mModel.mReferenceVelocities;
	for (std::size_t point = 0; point < reference.size(); ++point)
	{
		if (!detail::IsFinitePoint(reference[point]))
			throw std::invalid_argument("mModel.mReferenceVelocities[" + std::to_string(point) + "] must be finite");
	}

	std::vector<CompiledWorldParameters> parameters;
	parameters.reserve(inConfig.mWorlds.size());
	for (WorldIndex i = 0; i < inConfig.mWorlds.size(); ++i)
	{
		const auto &world = inConfig.mWorlds[i];
		const auto	scale = world.mParameters.mVelocityScale;
		const auto	prefix = "mWorlds[" + std::to_string(i) + "].";
		if (!std::isfinite(scale))
			throw std::invalid_argument(prefix + "mParameters.mVelocityScale must be finite");

		CompiledWorldParameters compiled{scale, {}};
		compiled.mVelocities.reserve(reference.size());
		for (std::size_t point = 0; point < reference.size(); ++point)
		{
			if (!detail::IsFinitePoint(world.mInitialPositions[point]))
				throw std::invalid_argument(prefix + "mInitialPositions[" + std::to_string(point) + "] must be finite");
			const auto velocity = reference[point] * scale;
			if (!detail::IsFinitePoint(velocity))
				throw std::invalid_argument(prefix + "mVelocities[" + std::to_string(point) + "] must be finite");
			compiled.mVelocities.push_back(velocity);
		}
		parameters.push_back(std::move(compiled));
	}
	return parameters;
}

struct SceneShells
{
	std::vector<detail::SceneMountAdapter::Shell> mEntries;

	~SceneShells()
	{
		while (!mEntries.empty())
			mEntries.pop_back();
	}
};

class SceneRoot final : public Plugin
{
  public:
	SceneRoot(std::span<const ScenePluginConfig> inPlugins, bool inRequireFlow, bool inSnapshot)
		: mPlugins(inPlugins), mRequireFlow(inRequireFlow), mSnapshot(inSnapshot) {}

	void Declare(Dependencies &outDependencies) const override
	{
		BatchSchedulerSlot().Declare(outDependencies);
		for (const auto &spec : mPlugins)
			outDependencies.Require<const Plugin>(spec.mSlot);
		if (mRequireFlow)
			StepFlowSlot().Declare(outDependencies);
		if (mSnapshot)
			SnapshotSlot().Declare(outDependencies);
	}

  private:
	void OnMount(PluginContext &) override {}

	std::span<const ScenePluginConfig> mPlugins;
	bool							   mRequireFlow;
	bool							   mSnapshot;
};
} // namespace

CapabilityConfig DefaultSceneCapabilities()
{
	CapabilityConfig capabilities;
	capabilities.Add(SequentialBatchSchedulerPlugin());
	capabilities.Add(IdentityDomainRandomizationPlugin());
	return capabilities;
}

std::unique_ptr<SceneRuntime::Impl> SceneRuntime::Impl::Compile(const SceneConfig &inConfig, const RuntimeConfig *inRuntime, const SnapshotOptions *inOptions)
{
	auto								 config = inConfig;
	const auto							 runtime = inRuntime != nullptr ? *inRuntime : RuntimeConfig{};
	const std::optional<SnapshotOptions> options = inOptions ? std::optional(*inOptions) : std::nullopt;
	ValidateStructure(config);
	auto						   parameters = CompileReferencePoints(config);
	std::vector<std::vector<Vec3>> initialPositions;
	initialPositions.reserve(config.mWorlds.size());
	for (auto &world : config.mWorlds)
		initialPositions.push_back(std::move(world.mInitialPositions));
	auto impl = std::make_unique<SceneRuntime::Impl>(CompiledModel{std::move(config.mModel.mReferenceVelocities)}, std::move(parameters), std::move(initialPositions));

	SceneShells shells;
	shells.mEntries.reserve(config.mPlugins.size());
	auto capabilities = std::move(config.mCapabilities);
	for (const auto &spec : config.mPlugins)
	{
		auto plugin = spec.mCreate(impl->mModel, impl->mParameters);
		if (!plugin)
			throw std::runtime_error("Scene plugin factory returned null: " + spec.mSlot + " (" + spec.mImplementation + ")");
		auto &shell = shells.mEntries.emplace_back(std::move(plugin), Dependencies{});
		shell.mPlugin->Declare(shell.mDependencies);
		capabilities.Add(detail::SceneMountAdapter::Register(spec, shell));
	}

	if (options)
	{
		capabilities.Add(CpuSnapshotPlugin());
		if (options->mReplacement)
		{
			if (options->mReplacement->GetSlot() != "hibiki.snapshot")
				throw std::invalid_argument("Snapshot replacement must implement hibiki.snapshot");
			capabilities.Replace(*options->mReplacement);
		}
	}
	SceneRoot root(config.mPlugins, inRuntime != nullptr, options.has_value());
	impl->mContext = capabilities.Mount(root);
	impl->mScheduler = &BatchSchedulerSlot().Get(*impl->mContext);
	const auto &flow = inRuntime != nullptr ? StepFlowSlot().Get(*impl->mContext) : detail::ReferenceStepFlow();
	impl->mFlow.emplace(flow, runtime.mEnabledInputs);
	impl->mWorlds.reserve(config.mWorlds.size());
	for (WorldIndex i = 0; i < config.mWorlds.size(); ++i)
		impl->mWorlds.push_back({impl->InitialState(i), impl->mModel, impl->mParameters[i]});
	if (options)
	{
		impl->mArchive = &SnapshotSlot().Get(*impl->mContext);
		impl->FreezeManifest(*options, runtime);
	}
	return impl;
}

SceneRuntime CompileScene(const SceneConfig &inConfig)
{
	return SceneRuntime(SceneRuntime::Impl::Compile(inConfig, nullptr));
}

SceneRuntime CompileRuntimeScene(const SceneConfig &inConfig, const RuntimeConfig &inRuntime)
{
	return SceneRuntime(SceneRuntime::Impl::Compile(inConfig, &inRuntime));
}

SceneRuntime CompileSnapshotScene(const SceneConfig &inConfig, const RuntimeConfig &inRuntime, const SnapshotOptions &inOptions)
{
	return SceneRuntime(SceneRuntime::Impl::Compile(inConfig, &inRuntime, &inOptions));
}
} // namespace HibikiPhysics
