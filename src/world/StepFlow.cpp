#include "SceneRuntimeInternal.h"
#include <exception>

namespace HibikiPhysics
{
const CapabilitySlot<const StepFlow> &StepFlowSlot()
{
	static const CapabilitySlot<const StepFlow> slot("hibiki.step_flow");
	return slot;
}

CapabilityRegistration ReferenceStepFlowPlugin()
{
	return StepFlowSlot().Factory("hibiki.reference_flow", []
								  { return std::make_unique<StepFlow>(detail::ReferenceStepFlow()); });
}

const StepOperation &ReferencePointOperation()
{
	static const auto operation = MakeSnapshotStepOperation<std::monostate>(
		"hibiki.reference_point", {{"hibiki.reference_motion_scale", 0.0, 4.0}},
		[](WorldIndex, const CompiledModel &, const CompiledWorldParameters &)
		{ return std::monostate{}; },
		[](const std::monostate &inState)
		{ return inState; },
		[](std::monostate &, StepContext &ioStep) -> StepOutcome
		{
			const auto	scale = ioStep.Input("hibiki.reference_motion_scale").value_or(1.0);
			const auto	positions = ioStep.Positions();
			const auto &velocities = ioStep.Parameters().mVelocities;
			for (std::size_t i = 0; i < positions.size(); ++i)
			{
				const auto velocity = scale == 1.0 ? velocities[i] : velocities[i] * scale;
				positions[i] = positions[i] + velocity * ioStep.Duration();
			}
			return std::nullopt;
		},
		{{"hibiki.reference_point.v1", "hibiki.monostate", 1, {}},
		 [](const std::monostate &)
		 { return std::vector<std::byte>{}; },
		 [](BoundedReader &, WorldIndex, const CompiledModel &, const CompiledWorldParameters &)
		 { return std::monostate{}; }});
	return operation;
}

namespace detail
{
const StepFlow &ReferenceStepFlow()
{
	static const StepFlow flow{{std::cref(ReferencePointOperation())}, [](StepCalls &ioCalls)
							   { ioCalls.Run(0); }};
	return flow;
}

FlowLayout::FlowLayout(const StepFlow &inFlow, std::span<const std::string> inEnabledInputs)
	: mExecute(inFlow.mExecute)
{
	if (!mExecute)
		throw std::invalid_argument("StepFlow mExecute must be set");

	std::map<std::string_view, const ScalarInput *, std::less<>> declarations;
	mOperations.reserve(inFlow.mOperations.size());
	for (const StepOperation &operation : inFlow.mOperations)
	{
		const auto &name = operation.mName;
		if (name.empty())
			throw std::invalid_argument("Step operation mName must not be empty");
		if (!mOperationIndices.emplace(name, mOperations.size()).second)
			throw std::invalid_argument("Duplicate step operation name: " + name);

		auto &layout = mOperations.emplace_back(operation, decltype(OperationLayout::mInputs){});
		for (const auto &input : operation.mInputs)
		{
			if (input.mName.empty())
				throw std::invalid_argument("Input mName must not be empty in step operation: " + name);
			if (!declarations.emplace(input.mName, &input).second)
				throw std::invalid_argument("Duplicate step input name: " + input.mName);
			if (!std::isfinite(input.mMinimum) || !std::isfinite(input.mMaximum) || input.mMinimum > input.mMaximum)
				throw std::invalid_argument("Input bounds must form a finite closed interval: " + input.mName);
			layout.mInputs.emplace(input.mName, std::nullopt);
		}
	}
	for (const auto &name : inEnabledInputs)
	{
		const auto declared = declarations.find(name);
		if (declared == declarations.end())
			throw std::invalid_argument("Enabled input has no declaration in the selected step flow: " + name);
		const auto &input = *declared->second;
		if (!mEnabledInputs.emplace(name, EnabledInput{mEnabledInputs.size(), input.mMinimum, input.mMaximum}).second)
			throw std::invalid_argument("Duplicate enabled input name: " + name);
	}
	for (auto &layout : mOperations)
	{
		for (auto &[name, index] : layout.mInputs)
		{
			const auto enabled = mEnabledInputs.find(name);
			if (enabled != mEnabledInputs.end())
				index = enabled->second.mIndex;
		}
	}
}

std::vector<std::any> FlowLayout::Initialize(WorldIndex inIndex, const CompiledModel &inModel, const CompiledWorldParameters &inParameters) const
{
	std::vector<std::any> states;
	states.reserve(mOperations.size());
	for (const auto &layout : mOperations)
		states.push_back(layout.mOperation.mInit(inIndex, inModel, inParameters));
	return states;
}

std::vector<std::any> FlowLayout::Clone(const WorldRecord &inWorld) const
{
	std::vector<std::any> states;
	states.reserve(mOperations.size());
	for (std::size_t i = 0; i < mOperations.size(); ++i)
		states.push_back(mOperations[i].mOperation.mClone(inWorld.mOperationStates[i]));
	return states;
}

std::any FlowLayout::ReadState(const WorldRecord &inWorld, std::string_view inOperation) const
{
	const auto operation = mOperationIndices.find(inOperation);
	if (operation == mOperationIndices.end())
		throw std::out_of_range("Unknown step operation: " + std::string(inOperation));
	const auto index = operation->second;
	return mOperations[index].mOperation.mClone(inWorld.mOperationStates[index]);
}

struct StepAttempt
{
	const FlowLayout  &mFlow;
	const WorldRecord &mWorld;
	double			   mDuration;
	AdvanceCandidate  &mCandidate;
	std::exception_ptr mException;

	void LatchException() noexcept
	{
		if (!mException)
			mException = std::current_exception();
	}

	[[noreturn]] void Rethrow() const
	{
		std::rethrow_exception(mException);
	}

	void Execute()
	{
		StepCalls calls(*this);
		try
		{
			mFlow.mExecute(calls);
		}
		catch (...)
		{
			LatchException();
		}
		if (mException)
			Rethrow();
	}
};

void ExecuteStep(const FlowLayout &inFlow, const WorldRecord &inWorld, double inDuration, AdvanceCandidate &ioCandidate)
{
	StepAttempt attempt{inFlow, inWorld, inDuration, ioCandidate, {}};
	attempt.Execute();
}
} // namespace detail

StepContext::StepContext(detail::StepAttempt &ioAttempt, std::size_t inOperation) noexcept
	: mAttempt(ioAttempt), mOperation(inOperation)
{
}

WorldIndex StepContext::World() const noexcept
{
	return mAttempt.mCandidate.mResult.mWorld;
}

double StepContext::BoundaryTime() const noexcept
{
	return mAttempt.mWorld.mState.mTime;
}

double StepContext::Duration() const noexcept
{
	return mAttempt.mDuration;
}

const CompiledModel &StepContext::Model() const noexcept
{
	return mAttempt.mWorld.mModel;
}

const CompiledWorldParameters &StepContext::Parameters() const noexcept
{
	return mAttempt.mWorld.mParameters;
}

std::span<Vec3> StepContext::Positions() const noexcept
{
	return mAttempt.mCandidate.mPositions;
}

std::optional<double> StepContext::Input(std::string_view inName) const
{
	try
	{
		const auto &inputs = mAttempt.mFlow.mOperations[mOperation].mInputs;
		const auto	input = inputs.find(inName);
		if (input == inputs.end())
			throw std::logic_error("Step operation read an undeclared input: " + std::string(inName));
		if (input->second)
			return mAttempt.mWorld.mPendingInputs[*input->second];
		return std::nullopt;
	}
	catch (...)
	{
		mAttempt.LatchException();
	}
	mAttempt.Rethrow();
}

StepCalls::StepCalls(detail::StepAttempt &ioAttempt) noexcept : mAttempt(ioAttempt)
{
}

WorldIndex StepCalls::World() const noexcept
{
	return mAttempt.mCandidate.mResult.mWorld;
}

double StepCalls::Duration() const noexcept
{
	return mAttempt.mDuration;
}

bool StepCalls::Run(std::size_t inOperationIndex)
{
	if (mAttempt.mException)
		return false;
	try
	{
		if (inOperationIndex >= mAttempt.mFlow.mOperations.size())
			throw std::logic_error("Step flow used an out-of-range operation index: " + std::to_string(inOperationIndex));

		auto &candidate = mAttempt.mCandidate;
		if (candidate.mError)
			return false;

		const auto &operation = mAttempt.mFlow.mOperations[inOperationIndex].mOperation;
		StepContext context(mAttempt, inOperationIndex);
		auto		failure = operation.mUpdate(candidate.mOperationStates[inOperationIndex], context);
		if (!mAttempt.mException && failure)
		{
			if (failure->mCode.empty() || failure->mMessage.empty())
				throw std::logic_error("Step failure code and message must not be empty: " + operation.mName);
			if (!candidate.mError)
				candidate.mError.emplace(World(), context.BoundaryTime(), candidate.mResult.mAcceptedSteps,
										 operation.mName, std::move(failure->mCode), std::move(failure->mMessage));
		}
		return !mAttempt.mException && !candidate.mError;
	}
	catch (...)
	{
		mAttempt.LatchException();
	}
	// Rethrow the latched exception after leaving the active catch handler.
	mAttempt.Rethrow();
}
} // namespace HibikiPhysics
