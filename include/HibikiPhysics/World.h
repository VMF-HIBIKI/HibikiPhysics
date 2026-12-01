#pragma once

#include <HibikiPhysics/Math.h>
#include <HibikiPhysics/Plugin.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <variant>
#include <vector>

namespace HibikiPhysics
{
struct SceneConfig;
struct ModelConfig;
struct WorldParameters;

using WorldIndex = std::size_t;

struct CompiledModel
{
	std::vector<Vec3> mReferenceVelocities;
};

struct CompiledWorldParameters
{
	double			  mVelocityScale;
	std::vector<Vec3> mVelocities;
};

struct WorldState
{
	std::vector<Vec3> mPositions;
	double			  mTime = 0.0;
	std::uint64_t	  mAcceptedSteps = 0;
};

struct StepBy
{
	double mDuration;
};

struct AdvanceTo
{
	double mTime;
};

using AdvanceRequest = std::variant<StepBy, AdvanceTo>;

enum class AdvanceStatus
{
	Accepted,
	AlreadyAtTarget,
	Rejected
};

enum class AdvanceReason
{
	None,
	TargetInPast,
	TimeOverflow,
	TimeNotAdvanced,
	StateNotFinite,
	StepCountOverflow
};

struct AdvanceResult
{
	WorldIndex	   mWorld;
	AdvanceRequest mRequest;
	double		   mCommittedTime;
	std::uint64_t  mAcceptedSteps;
	AdvanceStatus  mStatus;
	AdvanceReason  mReason;
};

// Serialize calls to the same scene. Independent scenes can run concurrently.
// A moved-from scene may only be assigned to or destroyed.
class SceneRuntime final
{
  public:
	SceneRuntime(SceneRuntime &&) noexcept;
	SceneRuntime &operator=(SceneRuntime &&) noexcept;
	~SceneRuntime();
	SceneRuntime(const SceneRuntime &) = delete;
	SceneRuntime &operator=(const SceneRuntime &) = delete;

	[[nodiscard]] std::size_t GetWorldCount() const noexcept;
	// Model, parameter and selection views borrow storage owned by this scene.
	[[nodiscard]] const CompiledModel					   &GetModel(WorldIndex inWorld) const;
	[[nodiscard]] const CompiledWorldParameters			   &GetParameters(WorldIndex inWorld) const;
	[[nodiscard]] WorldState								ReadState(WorldIndex inWorld) const;
	[[nodiscard]] std::span<const PluginContext::Selection> GetSelections() const noexcept;

	AdvanceResult Advance(WorldIndex inWorld, AdvanceRequest inRequest);
	// All-world results use ascending indices. Selected results follow selection order.
	std::vector<AdvanceResult> AdvanceAll(AdvanceRequest inRequest);
	std::vector<AdvanceResult> AdvanceBatch(std::span<const WorldIndex> inSelection, AdvanceRequest inRequest);

	void RequestModelChange(const ModelConfig &) const;
	void RequestParameterChange(WorldIndex inWorld, const WorldParameters &) const;

  private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;
	explicit SceneRuntime(std::unique_ptr<Impl> inImpl) noexcept;
	friend SceneRuntime CompileScene(const SceneConfig &);
};
} // namespace HibikiPhysics
