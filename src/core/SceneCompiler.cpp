#include <HibikiPhysics/Scene.h>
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
	explicit SceneRoot(std::span<const ScenePluginConfig> inPlugins) : mPlugins(inPlugins) {}

	void Declare(Dependencies &outDependencies) const override
	{
		BatchSchedulerSlot().Declare(outDependencies);
		for (const auto &spec : mPlugins)
			outDependencies.Require<const Plugin>(spec.mSlot);
	}

  private:
	void OnMount(PluginContext &) override {}

	std::span<const ScenePluginConfig> mPlugins;
};
} // namespace

CapabilityConfig DefaultSceneCapabilities()
{
	CapabilityConfig capabilities;
	capabilities.Add(SequentialBatchSchedulerPlugin());
	return capabilities;
}

SceneRuntime CompileScene(const SceneConfig &inConfig)
{
	auto config = inConfig;
	ValidateStructure(config);
	auto parameters = CompileReferencePoints(config);
	auto impl = std::make_unique<SceneRuntime::Impl>(CompiledModel{std::move(config.mModel.mReferenceVelocities)}, std::move(parameters));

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

	SceneRoot root(config.mPlugins);
	impl->mContext = capabilities.Mount(root);
	impl->mScheduler = &BatchSchedulerSlot().Get(*impl->mContext);
	impl->mWorlds.reserve(config.mWorlds.size());
	for (WorldIndex i = 0; i < config.mWorlds.size(); ++i)
		impl->mWorlds.push_back({impl->mModel, impl->mParameters[i], WorldState{std::move(config.mWorlds[i].mInitialPositions)}});
	return SceneRuntime(std::move(impl));
}
} // namespace HibikiPhysics
