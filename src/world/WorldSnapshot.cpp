#include "SceneRuntimeInternal.h"
#include "SnapshotInternal.h"
#include <HibikiPhysics/BuildInfo.h>
#include <HibikiPhysics/Scene.h>
#include <algorithm>
#include <exception>

namespace HibikiPhysics
{
namespace
{
using detail::SnapshotWriter;
using Code = SnapshotErrorCode;

bool HasBuiltinDescription(const PluginContext::Selection &inSelection)
{
	const auto &slot = inSelection.mSlot;
	const auto &id = inSelection.mImplementation;
	return (slot == "hibiki.batch_scheduler" && id == "hibiki.sequential_batch") ||
		   (slot == "hibiki.step_flow" && id == "hibiki.reference_flow") ||
		   (slot == "hibiki.snapshot" && id == "hibiki.cpu_snapshot.v1");
}

void WriteParticipant(SnapshotWriter &ioWriter, const SnapshotParticipant &inParticipant)
{
	ioWriter.String(inParticipant.mSlot);
	ioWriter.String(inParticipant.mImplementation);
	ioWriter.String(inParticipant.mBuild);
	ioWriter.Block(inParticipant.mConfiguration);
	ioWriter.U8(static_cast<std::uint8_t>(inParticipant.mState));
	ioWriter.String(inParticipant.mOperation);
}

void WriteInput(SnapshotWriter &ioWriter, const ScalarInput &inInput)
{
	ioWriter.String(inInput.mName);
	ioWriter.Double(inInput.mMinimum);
	ioWriter.Double(inInput.mMaximum);
}

// Retain the active cause while translating, then propagate outside the catch
// handler (the same exception boundary used for step callbacks).
struct CallbackError : SnapshotError, std::nested_exception
{
	using SnapshotError::SnapshotError;
};

template <class Callback>
auto InvokeCodec(std::string_view inPhase, WorldIndex inWorld, const detail::OperationLayout &inOperation, Callback inCallback)
{
	std::exception_ptr failure;
	try
	{
		return inCallback();
	}
	catch (const std::bad_alloc &)
	{
		failure = std::current_exception();
	}
	catch (...)
	{
		failure = std::make_exception_ptr(CallbackError(Code::CodecFailure, std::string(inPhase) + " failed for " + inOperation.Name() + " at World " + std::to_string(inWorld),
														inWorld, inOperation.Name()));
	}
	std::rethrow_exception(failure);
}

template <class Callback>
auto InvokeArchive(const char *inPhase, Callback inCallback)
{
	std::exception_ptr failure;
	try
	{
		return inCallback();
	}
	catch (const std::bad_alloc &)
	{
		failure = std::current_exception();
	}
	catch (const SnapshotError &)
	{
		failure = std::current_exception();
	}
	catch (...)
	{
		failure = std::make_exception_ptr(CallbackError(Code::CodecFailure, inPhase));
	}
	std::rethrow_exception(failure);
}

void CheckImage(const SnapshotImage &inImage, const SnapshotReadLimits &inLimits)
{
	const auto &expected = inLimits.mExpectedManifest;
	const auto &manifest = inImage.mManifest;
	if (manifest.mVersion != expected.mVersion || manifest.mBuild != expected.mBuild)
		throw SnapshotError(Code::BuildMismatch, "Project version or library build differs");
	for (std::size_t i = 0; i < expected.mSections.size(); ++i)
		if (manifest.mSections[i] != expected.mSections[i])
			throw SnapshotError(Code::ConfigMismatch, "Incompatible " + std::string(detail::SectionNames[i]));
	if (inImage.mWorldCount != inLimits.mWorldCount)
		throw SnapshotError(Code::ConfigMismatch, "Incompatible model World count");
	if (inImage.mRecords.size() > inLimits.mWorldCount)
		throw SnapshotError(Code::InvalidWorldSet, "Too many archive Worlds");
}

void CheckState(const SnapshotWorld &inRecord, const SnapshotReadLimits &inLimits, const detail::FlowLayout &inFlow)
{
	const auto &state = inRecord.mState;
	if (state.mPositions.size() != inLimits.mPoints || inRecord.mInputs.size() != inLimits.mInputs || inRecord.mOperations.size() != inLimits.mOperations)
		throw SnapshotError(Code::InvalidState, "World layout differs", inRecord.mIndex);
	if (!std::isfinite(state.mTime) || std::signbit(state.mTime) || ((state.mTime == 0.0) != (state.mAcceptedSteps == 0)))
		throw SnapshotError(Code::InvalidState, "Invalid accepted World clock", inRecord.mIndex);
	if (!std::ranges::all_of(state.mPositions, detail::IsFinitePoint))
		throw SnapshotError(Code::InvalidState, "Invalid World position", inRecord.mIndex);
	for (const auto &[name, input] : inFlow.mEnabledInputs)
	{
		const auto value = inRecord.mInputs[input.mIndex];
		if (value && (!std::isfinite(*value) || *value < input.mMinimum || *value > input.mMaximum))
			throw SnapshotError(Code::InvalidState, "Invalid input: " + name, inRecord.mIndex);
	}
}
} // namespace

void SceneRuntime::Impl::FreezeManifest(const SnapshotOptions &inOptions, const RuntimeConfig &inRuntime)
{
	SnapshotWriter model;
	model.Points(mModel.mReferenceVelocities);
	model.U64(mParameters.size());
	for (WorldIndex i = 0; i < mParameters.size(); ++i)
	{
		model.Double(mParameters[i].mVelocityScale);
		model.Points(mParameters[i].mVelocities);
		model.Points(mInitialPositions[i]);
	}

	std::map<std::string_view, const SnapshotParticipant *> descriptions;
	for (const auto &participant : inOptions.mParticipants)
		if (participant.mBuild.empty() || !descriptions.emplace(participant.mSlot, &participant).second)
			throw std::invalid_argument("Missing build or duplicate snapshot description for " + participant.mSlot);

	SnapshotWriter execution;
	execution.String("hibiki.cpu_runtime.v1");
	execution.U64(mContext->GetSelections().size());
	const auto markUnsupported = [this](const std::string &slot)
	{
		if (!mUnsupportedParticipant)
			mUnsupportedParticipant = slot;
	};
	for (const auto &selection : mContext->GetSelections())
	{
		const auto supplied = descriptions.find(selection.mSlot);
		if (supplied == descriptions.end())
		{
			if (!HasBuiltinDescription(selection))
				markUnsupported(selection.mSlot);
			WriteParticipant(execution, {selection.mSlot, selection.mImplementation, "builtin.v1", {}, SnapshotParticipation::Stateless, {}});
			continue;
		}
		const auto &participant = *supplied->second;
		if (HasBuiltinDescription(selection) || participant.mImplementation != selection.mImplementation)
			throw std::invalid_argument("Conflicting snapshot description for " + selection.mSlot);
		switch (participant.mState)
		{
		case SnapshotParticipation::OperationState:
		{
			const auto owner = mFlow->mOperationIndices.find(participant.mOperation);
			if (owner == mFlow->mOperationIndices.end() || !mFlow->mOperations[owner->second].Codec())
				markUnsupported(selection.mSlot);
			break;
		}
		case SnapshotParticipation::Stateless:
		case SnapshotParticipation::Reconstructible:
			if (!participant.mOperation.empty())
				throw std::invalid_argument("Unexpected snapshot operation for " + selection.mSlot);
			break;
		case SnapshotParticipation::Unsupported:
			markUnsupported(selection.mSlot);
			break;
		default:
			throw std::invalid_argument("Unknown snapshot participation for " + selection.mSlot);
		}
		WriteParticipant(execution, participant);
		descriptions.erase(supplied);
	}
	if (!descriptions.empty())
		throw std::invalid_argument("Unselected snapshot participant: " + std::string(descriptions.begin()->first));

	SnapshotWriter operations;
	SnapshotWriter inputs;
	operations.U64(mFlow->mOperations.size());
	inputs.U64(mFlow->mOperations.size());
	for (const auto &operation : mFlow->mOperations)
	{
		operations.String(operation.Name());
		operations.U8(operation.Codec().has_value());
		if (operation.Codec())
		{
			const auto &identity = operation.Codec()->mIdentity;
			operations.String(identity.mImplementation);
			operations.String(identity.mSchema);
			operations.U32(identity.mVersion);
			operations.Block(identity.mConfiguration);
		}
		operations.U64(operation.Inputs().size());
		inputs.String(operation.Name());
		inputs.U64(operation.Inputs().size());
		for (const auto &input : operation.Inputs())
		{
			WriteInput(operations, input);
			WriteInput(inputs, input);
			const auto index = operation.mInputs.at(input.mName);
			inputs.U8(index.has_value());
			if (index)
				inputs.U64(*index);
		}
	}
	inputs.U64(inRuntime.mEnabledInputs.size());
	for (const auto &name : inRuntime.mEnabledInputs)
		inputs.String(name);

	mManifest.emplace(GetVersion(), detail::LibraryBuildIdentity(), decltype(SnapshotManifest::mSections){std::move(model.mData), std::move(execution.mData), std::move(operations.mData), std::move(inputs.mData)});
}

std::vector<WorldIndex> SceneRuntime::Impl::SelectSnapshot(std::span<const WorldIndex> inSelection) const
{
	if (!mArchive)
		throw SnapshotError(Code::SnapshotUnavailable, "Compile the scene with snapshot support");
	auto selection = Select(inSelection);
	if (mUnsupportedParticipant)
		throw SnapshotError(Code::UnsupportedParticipant, "Unsupported snapshot participant in slot '" + *mUnsupportedParticipant + "'");
	for (const auto &operation : mFlow->mOperations)
		if (!operation.Codec())
			throw SnapshotError(Code::UnsupportedOperation, "Missing snapshot codec for " + operation.Name(), {}, operation.Name());
	return selection;
}

std::vector<std::byte> SceneRuntime::CaptureSnapshot(WorldIndex inWorld) const
{
	return CaptureSnapshotBatch({&inWorld, 1});
}

std::vector<std::byte> SceneRuntime::CaptureSnapshotBatch(std::span<const WorldIndex> inSelection) const
{
	const auto	  selection = mImpl->SelectSnapshot(inSelection);
	SnapshotImage image{*mImpl->mManifest, GetWorldCount(), {}};
	image.mRecords.reserve(selection.size());
	for (auto index : selection)
	{
		const auto	 &world = mImpl->mWorlds[index];
		SnapshotWorld record{index, world.mState, world.mPendingInputs, {}};
		for (std::size_t i = 0; i < world.mOperationStates.size(); ++i)
		{
			const auto &operation = mImpl->mFlow->mOperations[i];
			record.mOperations.push_back(InvokeCodec("Encode", index, operation, [&]
													 { return operation.Codec()->mEncode(world.mOperationStates[i]); }));
		}
		image.mRecords.push_back(std::move(record));
	}
	return InvokeArchive("Snapshot pack failed", [&]
						 { return mImpl->mArchive->Pack(image); });
}

void SceneRuntime::RestoreSnapshot(WorldIndex inWorld, std::span<const std::byte> inBytes)
{
	RestoreSnapshotBatch({&inWorld, 1}, inBytes);
}

void SceneRuntime::RestoreSnapshotBatch(std::span<const WorldIndex> inSelection, std::span<const std::byte> inBytes)
{
	const auto				 selection = mImpl->SelectSnapshot(inSelection);
	const auto				&flow = *mImpl->mFlow;
	const SnapshotReadLimits limits{*mImpl->mManifest, GetWorldCount(), mImpl->mModel.mReferenceVelocities.size(), flow.mEnabledInputs.size(), flow.mOperations.size()};
	auto					 image = InvokeArchive("Snapshot unpack failed", [&]
												   { return mImpl->mArchive->Unpack(inBytes, limits); });
	CheckImage(image, limits);
	std::vector<bool> present(GetWorldCount());
	for (const auto &record : image.mRecords)
	{
		if (record.mIndex >= present.size() || present[record.mIndex])
			throw SnapshotError(Code::InvalidWorldSet, "Duplicate or invalid archive World", record.mIndex);
		present[record.mIndex] = true;
	}
	std::vector<std::optional<std::size_t>> targets(GetWorldCount());
	for (std::size_t i = 0; i < selection.size(); ++i)
	{
		if (!present[selection[i]])
			throw SnapshotError(Code::InvalidWorldSet, "Missing selected World", selection[i]);
		targets[selection[i]] = i;
	}
	std::vector<detail::WorldReplacement> candidates(selection.size());
	for (auto &record : image.mRecords)
	{
		CheckState(record, limits, flow);
		std::vector<std::any> states;
		for (std::size_t i = 0; i < flow.mOperations.size(); ++i)
		{
			const auto &operation = flow.mOperations[i];
			states.push_back(InvokeCodec("Decode", record.mIndex, operation, [&]
										 {
				BoundedReader reader(record.mOperations[i]);
				auto state = operation.Codec()->mDecode(reader, record.mIndex, mImpl->mModel, mImpl->mParameters[record.mIndex]);
				if (reader.Remaining())
					throw std::invalid_argument("Trailing operation state bytes");
				return state; }));
		}
		if (const auto target = targets[record.mIndex])
			candidates[*target] = {std::move(record.mState), std::move(states), std::move(record.mInputs)};
	}
	for (std::size_t i = 0; i < selection.size(); ++i)
		detail::CommitReplacement(mImpl->mWorlds[selection[i]], candidates[i]);
}
} // namespace HibikiPhysics
