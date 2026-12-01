#pragma once

#include <HibikiPhysics/StepFlow.h>
#include <cmath>
#include <map>

namespace HibikiPhysics
{
class BatchScheduler;

namespace detail
{
struct WorldRecord
{
	const CompiledModel				  &mModel;
	const CompiledWorldParameters	  &mParameters;
	WorldState						   mState;
	std::vector<std::any>			   mOperationStates;
	std::vector<std::optional<double>> mPendingInputs;
};

struct AdvanceCandidate
{
	AdvanceResult					 mResult;
	std::vector<Vec3>				 mPositions;
	std::vector<std::any>			 mOperationStates;
	std::optional<RuntimeDiagnostic> mError;
};

struct OperationLayout
{
	const StepOperation											  &mOperation;
	std::map<std::string, std::optional<std::size_t>, std::less<>> mInputs;
};

struct EnabledInput
{
	std::size_t mIndex;
	double		mMinimum;
	double		mMaximum;
};

struct FlowLayout
{
	FlowLayout(const StepFlow &inFlow, std::span<const std::string> inEnabledInputs);

	[[nodiscard]] std::vector<std::any> Initialize(const WorldRecord &inWorld, WorldIndex inIndex) const;
	[[nodiscard]] std::vector<std::any> Clone(const WorldRecord &inWorld) const;
	[[nodiscard]] std::any				ReadState(const WorldRecord &inWorld, std::string_view inOperation) const;

	std::vector<OperationLayout>					 mOperations;
	std::map<std::string, std::size_t, std::less<>>	 mOperationIndices;
	std::map<std::string, EnabledInput, std::less<>> mEnabledInputs;
	std::function<void(StepCalls &)>				 mExecute;
};

[[nodiscard]] const StepFlow &ReferenceStepFlow();
void						  ExecuteStep(const FlowLayout &inFlow, const WorldRecord &inWorld, double inDuration, AdvanceCandidate &ioCandidate);

[[nodiscard]] inline bool IsFinitePoint(Vec3 inPoint) noexcept
{
	return std::isfinite(inPoint.mX) && std::isfinite(inPoint.mY) && std::isfinite(inPoint.mZ);
}

AdvanceCandidate PrepareAdvance(const FlowLayout &inFlow, const WorldRecord &inWorld, WorldIndex inIndex, AdvanceRequest inRequest);
void			 CommitAdvance(WorldRecord &ioWorld, AdvanceCandidate &ioCandidate) noexcept;
} // namespace detail

struct SceneRuntime::Impl
{
	Impl(CompiledModel inModel, std::vector<CompiledWorldParameters> inParameters)
		: mModel(std::move(inModel)), mParameters(std::move(inParameters)) {}
	~Impl()
	{
		while (!mWorlds.empty())
			mWorlds.pop_back();
	}

	static std::unique_ptr<Impl> Compile(const SceneConfig &inConfig, const RuntimeConfig *inRuntime);

	const CompiledModel						   mModel;
	const std::vector<CompiledWorldParameters> mParameters;
	std::unique_ptr<PluginContext>			   mContext;
	const BatchScheduler					  *mScheduler = nullptr;
	std::optional<const detail::FlowLayout>	   mFlow;
	std::vector<detail::WorldRecord>		   mWorlds;

	[[nodiscard]] WorldIndex			  ResolveIndex(WorldIndex inWorld) const;
	[[nodiscard]] std::vector<WorldIndex> Select(std::span<const WorldIndex> inSelection) const;
	[[nodiscard]] std::vector<WorldIndex> SelectAll() const;

	template <class Result>
	Result AdvanceOne(WorldIndex inWorld, AdvanceRequest inRequest);
	template <class Result>
	std::vector<Result> AdvanceSelected(std::span<const WorldIndex> inSelection, AdvanceRequest inRequest);
};
} // namespace HibikiPhysics
