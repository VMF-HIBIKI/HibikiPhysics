#pragma once

#include <HibikiPhysics/Math.h>
#include <HibikiPhysics/Plugin.h>
#include <any>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace HibikiPhysics
{
struct SceneConfig;
struct RuntimeConfig;
struct SnapshotOptions;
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

struct RuntimeDiagnostic
{
	// World boundary at the start of the input submission or attempted step.
	WorldIndex	  mWorld;
	double		  mBoundaryTime;
	std::uint64_t mAcceptedSteps;
	std::string	  mSource;
	std::string	  mCode;
	std::string	  mMessage;
};

struct InputResult
{
	std::optional<RuntimeDiagnostic> mError;
};

struct AdvanceReport
{
	// The diagnostic owns its strings and is present for every rejection.
	AdvanceResult					 mAdvance;
	std::optional<RuntimeDiagnostic> mError;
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

	// A legal value replaces the pending value for the next accepted step.
	[[nodiscard]] InputResult SubmitInput(WorldIndex inWorld, std::string_view inChannel, double inValue);
	// Returns a plugin-defined clone of the last accepted state.
	[[nodiscard]] std::any ReadOperationState(WorldIndex inWorld, std::string_view inOperation) const;

	AdvanceReport			   AdvanceWithReport(WorldIndex inWorld, AdvanceRequest inRequest);
	std::vector<AdvanceReport> AdvanceAllWithReport(AdvanceRequest inRequest);
	std::vector<AdvanceReport> AdvanceBatchWithReport(std::span<const WorldIndex> inSelection, AdvanceRequest inRequest);

	// Reset reinitializes selected Worlds from their compiled initial configuration.
	void Reset(WorldIndex inWorld);
	void ResetBatch(std::span<const WorldIndex> inSelection);

	// Capture owns all bytes. Restore validates the entire archive before replacing
	// selected Worlds by absolute index, including their pending inputs.
	[[nodiscard]] std::vector<std::byte> CaptureSnapshot(WorldIndex inWorld) const;
	[[nodiscard]] std::vector<std::byte> CaptureSnapshotBatch(std::span<const WorldIndex> inSelection) const;
	void								 RestoreSnapshot(WorldIndex inWorld, std::span<const std::byte> inBytes);
	void								 RestoreSnapshotBatch(std::span<const WorldIndex> inSelection, std::span<const std::byte> inBytes);

	void RequestModelChange(const ModelConfig &) const;
	void RequestParameterChange(WorldIndex inWorld, const WorldParameters &) const;

  private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;
	explicit SceneRuntime(std::unique_ptr<Impl> inImpl) noexcept;
	friend SceneRuntime CompileScene(const SceneConfig &);
	friend SceneRuntime CompileSnapshotScene(const SceneConfig &, const RuntimeConfig &, const SnapshotOptions &);
	friend SceneRuntime CompileRuntimeScene(const SceneConfig &, const RuntimeConfig &);
};
} // namespace HibikiPhysics
