#include <HibikiPhysics/FreeRigidScene.h>
#include "../math/SmallLinearAlgebra.h"
#include "../solver/RigidNewtonConfigValidation.h"
#include <format>
#include <limits>

namespace HibikiPhysics
{
namespace
{
constexpr char OperationName[] = "hibiki.free_rigid_body";
using WorldTable = std::shared_ptr<const std::vector<FreeRigidWorldConfig>>;

constexpr std::string_view FailureCode(RigidStepStatus inStatus)
{
	switch (inStatus)
	{
	case RigidStepStatus::Converged:
		break;
	case RigidStepStatus::IterationLimit:
		return "free_rigid.iteration_limit";
	case RigidStepStatus::Stagnation:
		return "free_rigid.stagnation";
	case RigidStepStatus::LineSearchFailed:
		return "free_rigid.line_search_failed";
	case RigidStepStatus::FactorizationFailed:
		return "free_rigid.factorization_failed";
	case RigidStepStatus::NonMinimumStationary:
		return "free_rigid.non_minimum_stationary";
	case RigidStepStatus::RotationIncrementLimit:
		return "free_rigid.rotation_increment_limit";
	case RigidStepStatus::NumericalFailure:
		return "free_rigid.numerical_failure";
	}
	return {};
}

// The solver tests exercise these stops with prepared warm starts.
static_assert(FailureCode(RigidStepStatus::Stagnation) == "free_rigid.stagnation");
static_assert(FailureCode(RigidStepStatus::FactorizationFailed) == "free_rigid.factorization_failed");
static_assert(FailureCode(RigidStepStatus::NonMinimumStationary) == "free_rigid.non_minimum_stationary");
static_assert(FailureCode(RigidStepStatus::RotationIncrementLimit) == "free_rigid.rotation_increment_limit");

std::string_view StageName(RigidFailureStage inStage)
{
	switch (inStage)
	{
	case RigidFailureStage::Prepare:
		return "Prepare";
	case RigidFailureStage::Evaluate:
		return "Evaluate";
	case RigidFailureStage::Direction:
		return "Direction";
	case RigidFailureStage::Search:
		return "Search";
	case RigidFailureStage::Reconstruct:
		return "Reconstruct";
	}
	throw std::logic_error("Unknown rigid failure stage");
}

StepOutcome Update(const FreeRigidWorldConfig &inRow, RigidBodyState &ioState, StepContext &ioContext)
{
	const auto input = [&](std::string_view inName)
	{ return ioContext.Input(inName).value_or(0); };
	const RigidStepLoads loads{inRow.mGravityWorld, {input(FreeRigidForceX), input(FreeRigidForceY), input(FreeRigidForceZ)}, {input(FreeRigidTorqueX), input(FreeRigidTorqueY), input(FreeRigidTorqueZ)}};
	const auto			 result = SolveFreeRigidStep(inRow.mProperties, ioState, loads, ioContext.Duration(), inRow.mNewton);
	if (result.mNextState.has_value() != (result.mStatus == RigidStepStatus::Converged))
		throw std::logic_error("Inconsistent free rigid step result");
	if (result.mNextState)
	{
		ioState = *result.mNextState;
		ioContext.Positions()[0] = ioState.GetComPose().GetPosition();
		return std::nullopt;
	}
	const auto code = FailureCode(result.mStatus);
	if (code.empty())
		throw std::logic_error("Unknown rigid step failure");
	const auto &diagnostics = result.mDiagnostics;
	auto		message = std::format("{} stage={} h={} iterations={} backtracks={}", code, diagnostics.mFailureStage ? StageName(*diagnostics.mFailureStage) : "unspecified", diagnostics.mStepSize, diagnostics.mIterations, diagnostics.mBacktracks);
	if (diagnostics.mFinalGradientInfinityNorm)
		message += std::format(" gradient_inf={}", *diagnostics.mFinalGradientInfinityNorm);
	return StepFailure{std::string(code), std::move(message)};
}

StepOperation MakeRigidOperation(const WorldTable &inRows)
{
	std::vector<ScalarInput> inputs;
	for (const auto *name : {FreeRigidForceX, FreeRigidForceY, FreeRigidForceZ, FreeRigidTorqueX, FreeRigidTorqueY, FreeRigidTorqueZ})
		inputs.push_back({name, std::numeric_limits<double>::lowest(), std::numeric_limits<double>::max()});
	return MakeStepOperation<RigidBodyState>(OperationName, std::move(inputs), [inRows](WorldIndex inWorld, const CompiledModel &, const CompiledWorldParameters &)
											 { return (*inRows)[inWorld].mInitialState; }, [](const RigidBodyState &inState)
											 { return inState; }, [inRows](RigidBodyState &ioState, StepContext &ioContext)
											 { return Update((*inRows)[ioContext.World()], ioState, ioContext); });
}

class FreeRigidFlow final : public StepFlow
{
  public:
	explicit FreeRigidFlow(const WorldTable &inRows) : mOperation(MakeRigidOperation(inRows))
	{
		mOperations.emplace_back(mOperation);
		mExecute = [](StepCalls &ioCalls)
		{ ioCalls.Run(0); };
	}
	FreeRigidFlow(const FreeRigidFlow &) = delete;
	FreeRigidFlow &operator=(const FreeRigidFlow &) = delete;

  private:
	StepOperation mOperation;
};
} // namespace

SceneRuntime CompileFreeRigidScene(std::span<const FreeRigidWorldConfig> inWorlds, const RuntimeConfig &inRuntime, CapabilityConfig inCapabilities)
{
	if (inWorlds.empty())
		throw std::invalid_argument("Free rigid scene requires at least one World");
	const auto	rows = std::make_shared<const std::vector<FreeRigidWorldConfig>>(inWorlds.begin(), inWorlds.end());
	SceneConfig scene;
	scene.mModel.mReferenceVelocities = {Vec3{}};
	scene.mWorlds.clear();
	scene.mWorlds.reserve(rows->size());
	for (const auto &row : *rows)
	{
		if (!Detail::IsFinite(row.mGravityWorld))
			throw std::invalid_argument(std::format("World {} requires finite mGravityWorld", scene.mWorlds.size()));
		Detail::ValidateRigidNewtonConfig(row.mNewton, std::format("World {} mNewton", scene.mWorlds.size()));
		scene.mWorlds.push_back({{}, {row.mInitialState.GetComPose().GetPosition()}});
	}
	scene.mCapabilities = std::move(inCapabilities);
	scene.mCapabilities.Add(StepFlowSlot().Factory("hibiki.free_rigid_flow", [rows]
												   { return std::make_unique<FreeRigidFlow>(rows); }));
	return CompileRuntimeScene(scene, inRuntime);
}

RigidBodyState ReadFreeRigidState(const SceneRuntime &inScene, WorldIndex inWorld)
{
	return std::any_cast<RigidBodyState>(inScene.ReadOperationState(inWorld, OperationName));
}
} // namespace HibikiPhysics
