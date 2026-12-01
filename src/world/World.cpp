#include "SceneRuntimeInternal.h"
#include <HibikiPhysics/BatchScheduler.h>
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
} // namespace

namespace detail
{
AdvanceCandidate PrepareAdvance(const WorldRecord &inWorld, WorldIndex inIndex, AdvanceRequest inRequest)
{
	const auto	 &state = inWorld.mState;
	AdvanceResult result{inIndex, inRequest, state.mTime, state.mAcceptedSteps, AdvanceStatus::Rejected, AdvanceReason::None};
	const auto	  reject = [&](AdvanceReason inReason) -> AdvanceCandidate
	{
		result.mReason = inReason;
		return {result, {}};
	};

	double duration;
	double time;
	if (const auto *step = std::get_if<StepBy>(&inRequest))
	{
		duration = step->mDuration;
		time = state.mTime + duration;
		if (!std::isfinite(time))
			return reject(AdvanceReason::TimeOverflow);
		if (time == state.mTime)
			return reject(AdvanceReason::TimeNotAdvanced);
	}
	else
	{
		time = std::get<AdvanceTo>(inRequest).mTime;
		if (time < state.mTime)
			return reject(AdvanceReason::TargetInPast);
		if (time == state.mTime)
		{
			result.mStatus = AdvanceStatus::AlreadyAtTarget;
			return {result, {}};
		}
		duration = time - state.mTime;
	}
	if (state.mAcceptedSteps == std::numeric_limits<std::uint64_t>::max())
		return reject(AdvanceReason::StepCountOverflow);

	std::vector<Vec3> positions;
	positions.reserve(state.mPositions.size());
	for (std::size_t i = 0; i < state.mPositions.size(); ++i)
	{
		const auto position = state.mPositions[i] + inWorld.mParameters.mVelocities[i] * duration;
		if (!IsFinitePoint(position))
			return reject(AdvanceReason::StateNotFinite);
		positions.push_back(position);
	}
	result.mCommittedTime = time;
	++result.mAcceptedSteps;
	result.mStatus = AdvanceStatus::Accepted;
	return {result, std::move(positions)};
}

void CommitAdvance(WorldRecord &ioWorld, AdvanceCandidate &ioCandidate) noexcept
{
	const auto &result = ioCandidate.mResult;
	if (result.mStatus != AdvanceStatus::Accepted)
		return;
	ioWorld.mState.mPositions.swap(ioCandidate.mPositions);
	ioWorld.mState.mTime = result.mCommittedTime;
	ioWorld.mState.mAcceptedSteps = result.mAcceptedSteps;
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

void SceneRuntime::RequestModelChange(const ModelConfig &) const
{
	throw std::logic_error("Compiled model is fixed; change SceneConfig and recompile the scene.");
}

void SceneRuntime::RequestParameterChange(WorldIndex inWorld, const WorldParameters &) const
{
	(void)mImpl->ResolveIndex(inWorld);
	throw std::logic_error("Compiled world parameters are fixed; change SceneConfig and recompile the scene.");
}

AdvanceResult SceneRuntime::Advance(WorldIndex inWorld, AdvanceRequest inRequest)
{
	auto &world = mImpl->mWorlds[mImpl->ResolveIndex(inWorld)];
	ValidateRequest(inRequest);
	auto candidate = detail::PrepareAdvance(world, inWorld, inRequest);
	detail::CommitAdvance(world, candidate);
	return candidate.mResult;
}

std::vector<AdvanceResult> SceneRuntime::AdvanceAll(AdvanceRequest inRequest)
{
	std::vector<WorldIndex> selection(GetWorldCount());
	std::iota(selection.begin(), selection.end(), WorldIndex{0});
	return mImpl->AdvanceSelected(selection, inRequest);
}

std::vector<AdvanceResult> SceneRuntime::AdvanceBatch(std::span<const WorldIndex> inSelection, AdvanceRequest inRequest)
{
	const std::vector<WorldIndex>  selection(inSelection.begin(), inSelection.end());
	std::unordered_set<WorldIndex> selected;
	selected.reserve(selection.size());
	for (const auto index : selection)
	{
		if (!selected.insert(mImpl->ResolveIndex(index)).second)
			throw std::invalid_argument("Duplicate World index: " + std::to_string(index));
	}
	return mImpl->AdvanceSelected(selection, inRequest);
}

std::vector<AdvanceResult> SceneRuntime::Impl::AdvanceSelected(std::span<const WorldIndex> inSelection, AdvanceRequest inRequest)
{
	ValidateRequest(inRequest);
	if (inSelection.empty())
		return {};

	const auto							  count = inSelection.size();
	std::vector<detail::AdvanceCandidate> candidates(count);
	std::vector<AdvanceResult>			  results(count);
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
		candidates[task] = detail::PrepareAdvance(mWorlds[index], index, inRequest);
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
	for (std::size_t task = 0; task < count; ++task)
	{
		detail::CommitAdvance(mWorlds[inSelection[task]], candidates[task]);
		results[task] = candidates[task].mResult;
	}
	return results;
}
} // namespace HibikiPhysics
