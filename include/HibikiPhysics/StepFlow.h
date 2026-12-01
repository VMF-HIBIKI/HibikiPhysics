#pragma once

#include <HibikiPhysics/SnapshotCodec.h>
#include <functional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace HibikiPhysics
{
namespace detail
{
struct FlowLayout;
struct OperationLayout;
struct StepAttempt;

template <class Callback>
bool IsEmptyStepCallback(const Callback &inCallback)
{
	if constexpr (std::is_pointer_v<Callback> || std::is_member_pointer_v<Callback>)
		return inCallback == nullptr;
	return false;
}

template <class Signature>
bool IsEmptyStepCallback(const std::function<Signature> &inCallback)
{
	return !inCallback;
}
} // namespace detail

struct ScalarInput
{
	std::string mName;
	double		mMinimum;
	double		mMaximum;
};

struct StepFailure
{
	std::string mCode;
	std::string mMessage;
};

using StepOutcome = std::optional<StepFailure>;

// The view and its borrowed data are valid only during this operation call.
class StepContext
{
  public:
	StepContext(const StepContext &) = delete;
	StepContext &operator=(const StepContext &) = delete;

	[[nodiscard]] WorldIndex					 World() const noexcept;
	[[nodiscard]] double						 BoundaryTime() const noexcept;
	[[nodiscard]] double						 Duration() const noexcept;
	[[nodiscard]] const CompiledModel			&Model() const noexcept;
	[[nodiscard]] const CompiledWorldParameters &Parameters() const noexcept;
	[[nodiscard]] std::span<Vec3>				 Positions() const noexcept;
	// Reads a channel declared by this operation. Disabled and unset values are empty.
	[[nodiscard]] std::optional<double> Input(std::string_view inName) const;

  private:
	StepContext(detail::StepAttempt &ioAttempt, std::size_t inOperation) noexcept;
	detail::StepAttempt &mAttempt;
	std::size_t			 mOperation;
	friend class StepCalls;
};

namespace detail
{
template <class T, class Init, class Clone, class Update>
concept StepOperationCallbacks =
	std::is_object_v<T> && std::is_same_v<T, std::remove_cv_t<T>> &&
	std::is_copy_constructible_v<T> && std::is_nothrow_destructible_v<T> &&
	std::is_copy_constructible_v<Init> && std::is_copy_constructible_v<Clone> && std::is_copy_constructible_v<Update> &&
	requires(Init &inInit, Clone &inClone, Update &inUpdate, WorldIndex inWorld, const CompiledModel &inModel,
			 const CompiledWorldParameters &inParameters, const T &inState, T &ioState, StepContext &ioContext) {
		T(std::invoke(inInit, inWorld, inModel, inParameters));
		T(std::invoke(inClone, inState));
		StepOutcome(std::invoke(inUpdate, ioState, ioContext));
	};
} // namespace detail

class StepOperation
{
  private:
	using InitCallback = std::function<std::any(WorldIndex, const CompiledModel &, const CompiledWorldParameters &)>;
	using CloneCallback = std::function<std::any(const std::any &)>;
	using UpdateCallback = std::function<StepOutcome(std::any &, StepContext &)>;

	StepOperation(std::string inName, std::vector<ScalarInput> inInputs, InitCallback inInit, CloneCallback inClone, UpdateCallback inUpdate)
		: mName(std::move(inName)), mInputs(std::move(inInputs)), mInit(std::move(inInit)), mClone(std::move(inClone)), mUpdate(std::move(inUpdate)) {}

	std::string				 mName;
	std::vector<ScalarInput> mInputs;
	InitCallback			 mInit;
	CloneCallback			 mClone;
	UpdateCallback			 mUpdate;

	template <class T, class Init, class Clone, class Update>
		requires detail::StepOperationCallbacks<T, Init, Clone, Update>
	friend StepOperation					MakeStepOperation(std::string, std::vector<ScalarInput>, Init, Clone, Update);
	std::optional<OperationCodec<std::any>> mCodec;
	template <class T, class Init, class Clone, class Update>
		requires detail::StepOperationCallbacks<T, Init, Clone, Update>
	friend StepOperation MakeSnapshotStepOperation(std::string, std::vector<ScalarInput>, Init, Clone, Update, OperationCodec<T>);
	friend struct detail::OperationLayout;
	friend struct detail::FlowLayout;
	friend class StepCalls;
};

// Clone must produce an independently mutable value. Clone and update can be
// invoked concurrently for different Worlds. Keep mutable history in T.
template <class T, class Init, class Clone, class Update>
	requires detail::StepOperationCallbacks<T, Init, Clone, Update>
[[nodiscard]] StepOperation MakeStepOperation(std::string inName, std::vector<ScalarInput> inInputs,
											  Init inInit, Clone inClone, Update inUpdate)
{
	if (detail::IsEmptyStepCallback(inInit) || detail::IsEmptyStepCallback(inClone) || detail::IsEmptyStepCallback(inUpdate))
		throw std::invalid_argument("Step operation has an empty callback: " + inName);

	return StepOperation(
		std::move(inName), std::move(inInputs),
		[init = std::move_if_noexcept(inInit)](WorldIndex inWorld, const CompiledModel &inModel, const CompiledWorldParameters &inParameters) mutable
		{
			T state(std::invoke(init, inWorld, inModel, inParameters));
			return std::any(std::in_place_type<T>, std::move_if_noexcept(state));
		},
		[clone = std::move_if_noexcept(inClone)](const std::any &inState) mutable
		{
			T state(std::invoke(clone, std::any_cast<const T &>(inState)));
			return std::any(std::in_place_type<T>, std::move_if_noexcept(state));
		},
		[update = std::move_if_noexcept(inUpdate)](std::any &ioState, StepContext &ioContext) mutable -> StepOutcome
		{
			return StepOutcome(std::invoke(update, std::any_cast<T &>(ioState), ioContext));
		});
}

// Init must reproduce the same initial state from the frozen configuration at reset.
template <class T, class Init, class Clone, class Update>
	requires detail::StepOperationCallbacks<T, Init, Clone, Update>
[[nodiscard]] StepOperation MakeSnapshotStepOperation(std::string inName, std::vector<ScalarInput> inInputs,
													  Init inInit, Clone inClone, Update inUpdate, OperationCodec<T> inCodec)
{
	if (!inCodec.mEncode || !inCodec.mDecode || inCodec.mIdentity.mImplementation.empty() || inCodec.mIdentity.mSchema.empty())
		throw std::invalid_argument("Incomplete snapshot codec: " + inName);
	auto operation = MakeStepOperation<T>(std::move(inName), std::move(inInputs), std::move_if_noexcept(inInit), std::move_if_noexcept(inClone), std::move_if_noexcept(inUpdate));
	operation.mCodec.emplace(std::move(inCodec.mIdentity), [encode = std::move(inCodec.mEncode)](const std::any &inState)
							 { return encode(std::any_cast<const T &>(inState)); }, [decode = std::move(inCodec.mDecode)](BoundedReader &ioReader, WorldIndex inWorld, const CompiledModel &inModel, const CompiledWorldParameters &inParameters)
							 {
			T state(decode(ioReader, inWorld, inModel, inParameters));
			return std::any(std::in_place_type<T>, std::move_if_noexcept(state)); });
	return operation;
}

// Synchronous view of a single attempted step. Do not retain it or reenter
// the scene from a callback.
class StepCalls
{
  public:
	StepCalls(const StepCalls &) = delete;
	StepCalls &operator=(const StepCalls &) = delete;

	[[nodiscard]] WorldIndex World() const noexcept;
	[[nodiscard]] double	 Duration() const noexcept;
	// A failure prevents further updates. A latched exception still escapes
	// the advance when Execute ends, even if a callback caught it.
	bool Run(std::size_t inOperationIndex);

  private:
	explicit StepCalls(detail::StepAttempt &ioAttempt) noexcept;
	detail::StepAttempt &mAttempt;
	friend struct detail::StepAttempt;
};

struct StepFlow
{
	// Operations must stay valid and unmodified for the scene's lifetime.
	// Execute must be safe to run concurrently for different Worlds.
	std::vector<std::reference_wrapper<const StepOperation>> mOperations;
	std::function<void(StepCalls &)>						 mExecute;
};

[[nodiscard]] const CapabilitySlot<const StepFlow> &StepFlowSlot();
[[nodiscard]] CapabilityRegistration				ReferenceStepFlowPlugin();
// Uses hibiki.reference_motion_scale in [0, 4] when enabled, defaulting to 1.
[[nodiscard]] const StepOperation &ReferencePointOperation();
} // namespace HibikiPhysics
