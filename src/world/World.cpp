#include "SceneRuntimeInternal.h"
#include <HibikiPhysics/BatchScheduler.h>
#include <algorithm>
#include <atomic>
#include <iomanip>
#include <limits>
#include <numeric>
#include <sstream>
#include <unordered_set>

namespace HibikiPhysics
{
namespace
{
[[noreturn]] void RejectRequest(const char *inRule, double inValue)
{
	std::ostringstream message;
	message << inRule << std::setprecision(std::numeric_limits<double>::max_digits10) << inValue;
	throw std::invalid_argument(message.str());
}

void ValidateRequest(AdvanceRequest inRequest)
{
	if (const auto *step = std::get_if<StepBy>(&inRequest))
	{
		if (!std::isfinite(step->mDuration) || step->mDuration <= 0.0)
			RejectRequest("StepBy duration must be finite and positive: ", step->mDuration);
	}
	else
	{
		const auto target = std::get<AdvanceTo>(inRequest).mTime;
		if (!std::isfinite(target) || target < 0.0)
			RejectRequest("AdvanceTo time must be finite and nonnegative: ", target);
	}
}

enum class TaskState
{
	Pending,
	Claimed,
	Complete
};

template <class Result>
Result ProjectResult(detail::AdvanceCandidate &ioCandidate) noexcept
{
	static_assert(std::is_nothrow_copy_constructible_v<AdvanceResult>);
	static_assert(std::is_nothrow_move_constructible_v<std::optional<RuntimeDiagnostic>>);
	static_assert(std::is_nothrow_move_constructible_v<Result>);
	if constexpr (std::is_same_v<Result, AdvanceReport>)
		return {ioCandidate.mResult, std::move(ioCandidate.mError)};
	else
		return ioCandidate.mResult;
}
} // namespace

namespace detail
{
AdvanceCandidate PrepareAdvance(const FlowLayout &inFlow, const WorldRecord &inWorld, WorldIndex inIndex, AdvanceRequest inRequest)
{
	const auto	 &state = inWorld.mState;
	AdvanceResult result{inIndex, inRequest, state.mTime, state.mAcceptedSteps, AdvanceStatus::Rejected, AdvanceReason::None};
	const auto	  reject = [&](AdvanceReason inReason, const char *inCode, const char *inMessage) -> AdvanceCandidate
	{
		result.mReason = inReason;
		return {result, {}, {}, RuntimeDiagnostic{inIndex, state.mTime, state.mAcceptedSteps, "world", inCode, inMessage}};
	};

	double duration;
	double time;
	if (const auto *step = std::get_if<StepBy>(&inRequest))
	{
		duration = step->mDuration;
		time = state.mTime + duration;
		if (!std::isfinite(time))
			return reject(AdvanceReason::TimeOverflow, "world.time_overflow", "The requested step would overflow the World clock.");
		if (time == state.mTime)
			return reject(AdvanceReason::TimeNotAdvanced, "world.time_not_advanced", "The duration is too small to advance the World clock.");
	}
	else
	{
		time = std::get<AdvanceTo>(inRequest).mTime;
		if (time < state.mTime)
			return reject(AdvanceReason::TargetInPast, "world.target_in_past", "The target precedes the last accepted World boundary.");
		if (time == state.mTime)
		{
			result.mStatus = AdvanceStatus::AlreadyAtTarget;
			return {result, {}, {}, {}};
		}
		duration = time - state.mTime;
	}
	if (state.mAcceptedSteps == std::numeric_limits<std::uint64_t>::max())
		return reject(AdvanceReason::StepCountOverflow, "world.step_count_overflow", "The accepted step count cannot be incremented.");

	AdvanceCandidate candidate{result, state.mPositions, inFlow.Clone(inWorld), {}};
	ExecuteStep(inFlow, inWorld, duration, candidate);
	if (candidate.mError)
		return candidate;
	if (!std::ranges::all_of(candidate.mPositions, IsFinitePoint))
		return reject(AdvanceReason::StateNotFinite, "world.state_not_finite", "The step produced a non-finite position.");

	candidate.mResult.mCommittedTime = time;
	++candidate.mResult.mAcceptedSteps;
	candidate.mResult.mStatus = AdvanceStatus::Accepted;
	return candidate;
}

void CommitReplacement(WorldRecord &ioWorld, WorldReplacement &ioReplacement) noexcept
{
	static_assert(noexcept(ioWorld.mState.mPositions.swap(ioReplacement.mState.mPositions)));
	static_assert(noexcept(ioWorld.mOperationStates.swap(ioReplacement.mOperationStates)));
	static_assert(noexcept(ioWorld.mPendingInputs.swap(ioReplacement.mPendingInputs)));
	ioWorld.mState.mPositions.swap(ioReplacement.mState.mPositions);
	ioWorld.mOperationStates.swap(ioReplacement.mOperationStates);
	ioWorld.mPendingInputs.swap(ioReplacement.mPendingInputs);
	ioWorld.mState.mTime = ioReplacement.mState.mTime;
	ioWorld.mState.mAcceptedSteps = ioReplacement.mState.mAcceptedSteps;
}

void CommitAdvance(WorldRecord &ioWorld, AdvanceCandidate &ioCandidate) noexcept
{
	const auto &result = ioCandidate.mResult;
	if (result.mStatus != AdvanceStatus::Accepted)
		return;
	static_assert(noexcept(ioWorld.mState.mPositions.swap(ioCandidate.mPositions)));
	static_assert(noexcept(ioWorld.mOperationStates.swap(ioCandidate.mOperationStates)));
	static_assert(noexcept(std::declval<std::optional<double> &>().reset()));
	ioWorld.mState.mPositions.swap(ioCandidate.mPositions);
	ioWorld.mOperationStates.swap(ioCandidate.mOperationStates);
	ioWorld.mState.mTime = result.mCommittedTime;
	ioWorld.mState.mAcceptedSteps = result.mAcceptedSteps;
	for (auto &input : ioWorld.mPendingInputs)
		input.reset();
}
} // namespace detail

SceneRuntime::SceneRuntime(std::unique_ptr<Impl> inImpl) noexcept : mImpl(std::move(inImpl))
{
}
SceneRuntime::SceneRuntime(SceneRuntime &&) noexcept = default;
SceneRuntime &SceneRuntime::operator=(SceneRuntime &&) noexcept = default;
SceneRuntime::~SceneRuntime() = default;

WorldIndex SceneRuntime::Impl::ResolveIndex(WorldIndex inWorld) const
{
	if (inWorld >= mWorlds.size())
		throw std::out_of_range("World index out of range: " + std::to_string(inWorld));
	return inWorld;
}

std::size_t SceneRuntime::GetWorldCount() const noexcept
{
	return mImpl->mWorlds.size();
}

const CompiledModel &SceneRuntime::GetModel(WorldIndex inWorld) const
{
	return mImpl->mWorlds[mImpl->ResolveIndex(inWorld)].mModel;
}

const CompiledWorldParameters &SceneRuntime::GetParameters(WorldIndex inWorld) const
{
	return mImpl->mWorlds[mImpl->ResolveIndex(inWorld)].mParameters;
}

WorldState SceneRuntime::ReadState(WorldIndex inWorld) const
{
	return mImpl->mWorlds[mImpl->ResolveIndex(inWorld)].mState;
}

std::span<const PluginContext::Selection> SceneRuntime::GetSelections() const noexcept
{
	return mImpl->mContext->GetSelections();
}

detail::WorldReplacement SceneRuntime::Impl::InitialState(WorldIndex inWorld) const
{
	return {WorldState{mInitialPositions[inWorld]}, mFlow->Initialize(inWorld, mModel, mParameters[inWorld]),
			std::vector<std::optional<double>>(mFlow->mEnabledInputs.size())};
}

void SceneRuntime::Reset(WorldIndex inWorld)
{
	ResetBatch({&inWorld, 1});
}

void SceneRuntime::ResetBatch(std::span<const WorldIndex> inSelection)
{
	const auto							  selection = mImpl->Select(inSelection);
	std::vector<detail::WorldReplacement> candidates;
	candidates.reserve(selection.size());
	for (auto index : selection)
		candidates.push_back(mImpl->InitialState(index));
	for (std::size_t i = 0; i < selection.size(); ++i)
		detail::CommitReplacement(mImpl->mWorlds[selection[i]], candidates[i]);
}

void SceneRuntime::RequestModelChange(const ModelConfig &) const
{
	throw std::logic_error("Compiled model is fixed; change SceneConfig and recompile the scene.");
}

void SceneRuntime::RequestParameterChange(WorldIndex inWorld, const WorldParameters &) const
{
	(void)mImpl->ResolveIndex(inWorld);
	throw std::logic_error("Compiled world parameters are fixed; change SceneConfig and recompile the scene.");
}

InputResult SceneRuntime::SubmitInput(WorldIndex inWorld, std::string_view inChannel, double inValue)
{
	auto	   &world = mImpl->mWorlds[mImpl->ResolveIndex(inWorld)];
	const auto &enabledInputs = mImpl->mFlow->mEnabledInputs;
	const auto	enabled = enabledInputs.find(inChannel);
	const auto	reject = [&](const char *inCode, const char *inMessage) -> InputResult
	{
		return {RuntimeDiagnostic{inWorld, world.mState.mTime, world.mState.mAcceptedSteps, std::string(inChannel), inCode, inMessage}};
	};
	if (enabled == enabledInputs.end())
		return reject("input.disabled", "The channel must be enabled at scene compilation.");
	if (!std::isfinite(inValue))
		return reject("input.non_finite", "The input value must be finite.");
	const auto &input = enabled->second;
	if (inValue < input.mMinimum || inValue > input.mMaximum)
		return reject("input.out_of_range", "The input value must be within the declared closed interval.");
	world.mPendingInputs[input.mIndex] = inValue;
	return {};
}

std::any SceneRuntime::ReadOperationState(WorldIndex inWorld, std::string_view inOperation) const
{
	const auto &world = mImpl->mWorlds[mImpl->ResolveIndex(inWorld)];
	return mImpl->mFlow->ReadState(world, inOperation);
}

std::vector<WorldIndex> SceneRuntime::Impl::SelectAll() const
{
	std::vector<WorldIndex> selection(mWorlds.size());
	std::iota(selection.begin(), selection.end(), WorldIndex{0});
	return selection;
}

std::vector<WorldIndex> SceneRuntime::Impl::Select(std::span<const WorldIndex> inSelection) const
{
	std::vector<WorldIndex>		   selection(inSelection.begin(), inSelection.end());
	std::unordered_set<WorldIndex> selected;
	selected.reserve(selection.size());
	for (const auto index : selection)
	{
		if (!selected.insert(ResolveIndex(index)).second)
			throw std::invalid_argument("Duplicate World index: " + std::to_string(index));
	}
	return selection;
}

template <class Result>
Result SceneRuntime::Impl::AdvanceOne(WorldIndex inWorld, AdvanceRequest inRequest)
{
	auto &world = mWorlds[ResolveIndex(inWorld)];
	ValidateRequest(inRequest);
	auto candidate = detail::PrepareAdvance(*mFlow, world, inWorld, inRequest);
	auto result = ProjectResult<Result>(candidate);
	detail::CommitAdvance(world, candidate);
	return result;
}

template <class Result>
std::vector<Result> SceneRuntime::Impl::AdvanceSelected(std::span<const WorldIndex> inSelection, AdvanceRequest inRequest)
{
	ValidateRequest(inRequest);
	if (inSelection.empty())
		return {};

	const auto							  count = inSelection.size();
	std::vector<detail::AdvanceCandidate> candidates(count);
	std::vector<std::atomic<TaskState>>	  tasks(count);
	std::atomic<bool>					  protocolViolation{false};
	const auto							  prepareTask = [&](std::size_t task)
	{
		if (task >= count)
		{
			protocolViolation.store(true, std::memory_order_relaxed);
			throw std::logic_error("Batch scheduler invoked an out-of-range task: " + std::to_string(task));
		}
		auto expected = TaskState::Pending;
		if (!tasks[task].compare_exchange_strong(expected, TaskState::Claimed, std::memory_order_relaxed))
		{
			protocolViolation.store(true, std::memory_order_relaxed);
			throw std::logic_error("Batch scheduler invoked a duplicate task: " + std::to_string(task));
		}
		const auto index = inSelection[task];
		candidates[task] = detail::PrepareAdvance(*mFlow, mWorlds[index], index, inRequest);
		tasks[task].store(TaskState::Complete, std::memory_order_relaxed);
	};
	mScheduler->Run(count, prepareTask);

	if (protocolViolation.load(std::memory_order_relaxed))
		throw std::logic_error("Batch scheduler invoked a duplicate or out-of-range task");
	for (std::size_t task = 0; task < count; ++task)
	{
		if (tasks[task].load(std::memory_order_relaxed) != TaskState::Complete)
			throw std::logic_error("Batch scheduler did not complete task: " + std::to_string(task));
	}
	// Allocate and materialize every result before publishing any World.
	std::vector<Result> results;
	static_assert(std::is_nothrow_move_constructible_v<decltype(results)>);
	results.reserve(count);
	for (auto &candidate : candidates)
		results.push_back(ProjectResult<Result>(candidate));
	for (std::size_t task = 0; task < count; ++task)
		detail::CommitAdvance(mWorlds[inSelection[task]], candidates[task]);
	return results;
}

AdvanceResult SceneRuntime::Advance(WorldIndex inWorld, AdvanceRequest inRequest)
{
	return mImpl->AdvanceOne<AdvanceResult>(inWorld, inRequest);
}

std::vector<AdvanceResult> SceneRuntime::AdvanceAll(AdvanceRequest inRequest)
{
	return mImpl->AdvanceSelected<AdvanceResult>(mImpl->SelectAll(), inRequest);
}

std::vector<AdvanceResult> SceneRuntime::AdvanceBatch(std::span<const WorldIndex> inSelection, AdvanceRequest inRequest)
{
	return mImpl->AdvanceSelected<AdvanceResult>(mImpl->Select(inSelection), inRequest);
}

AdvanceReport SceneRuntime::AdvanceWithReport(WorldIndex inWorld, AdvanceRequest inRequest)
{
	return mImpl->AdvanceOne<AdvanceReport>(inWorld, inRequest);
}

std::vector<AdvanceReport> SceneRuntime::AdvanceAllWithReport(AdvanceRequest inRequest)
{
	return mImpl->AdvanceSelected<AdvanceReport>(mImpl->SelectAll(), inRequest);
}

std::vector<AdvanceReport> SceneRuntime::AdvanceBatchWithReport(std::span<const WorldIndex> inSelection, AdvanceRequest inRequest)
{
	return mImpl->AdvanceSelected<AdvanceReport>(mImpl->Select(inSelection), inRequest);
}
} // namespace HibikiPhysics
