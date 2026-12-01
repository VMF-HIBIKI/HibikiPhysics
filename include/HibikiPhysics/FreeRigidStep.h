#pragma once

#include <HibikiPhysics/RigidBody.h>
#include <cstddef>
#include <optional>
#include <vector>

namespace HibikiPhysics
{
enum class RigidStepStatus
{
	Converged,
	IterationLimit,
	Stagnation,
	LineSearchFailed,
	FactorizationFailed,
	NonMinimumStationary,
	RotationIncrementLimit,
	NumericalFailure
};

enum class RigidFailureStage
{
	Prepare,
	Evaluate,
	Direction,
	Search,
	Reconstruct
};

enum class RigidProposalStatus
{
	Accepted,
	Unchanged,
	NonFinite,
	RotationIncrementLimit,
	ArmijoRejected
};

struct RigidTrial
{
	Vec3 mPositionOffsetWorld;
	Quat mRotationOffsetWorld;
};

struct RigidPotentialEvaluation
{
	double mEnergy;
	Vec3   mTranslationGradient;
	Vec3   mRotationGradient;
	Mat3   mTranslationHessian;
	Mat3   mMixedHessian;
	Mat3   mRotationHessian;
};

struct RigidNewtonConfig
{
	double		mGradientTolerance = 1e-10;
	std::size_t mMaxIterations = 32;
	double		mArmijo = 1e-4;
	double		mShrink = 0.5;
	std::size_t mMaxBacktracks = 24;
	double		mMinAlpha = 0x1p-24;
	double		mInitialRelativeDamping = 1e-6;
	double		mDampingGrowth = 10;
	std::size_t mMaxDampingRetries = 12;
	bool		mRecordTrace = false;
};

struct RigidNewtonIteration
{
	double		mEnergyBefore;
	double		mEnergyAfter;
	double		mEnergyChange;
	double		mSlope;
	double		mAlpha;
	double		mGradientInfinityNorm;
	double		mRelativeDamping;
	std::size_t mBacktracks;
};

struct RigidStepDiagnostics
{
	RigidStepStatus					   mStatus = RigidStepStatus::NumericalFailure;
	std::optional<RigidFailureStage>   mFailureStage;
	double							   mStepSize = 0;
	std::size_t						   mIterations = 0;
	std::size_t						   mEvaluationCount = 0;
	std::size_t						   mDampingRetries = 0;
	std::size_t						   mBacktracks = 0;
	std::size_t						   mNonFiniteTrials = 0;
	std::optional<double>			   mInitialEnergy;
	std::optional<double>			   mFinalEnergy;
	std::optional<double>			   mInitialGradientInfinityNorm;
	std::optional<double>			   mFinalGradientInfinityNorm;
	std::optional<double>			   mFinalTranslationResidual;
	std::optional<double>			   mFinalRotationResidual;
	std::optional<double>			   mLastTranslationIncrementNorm;
	std::optional<double>			   mLastRotationIncrementNorm;
	std::optional<double>			   mLastAlpha;
	std::optional<double>			   mLastSlope;
	std::optional<double>			   mLastRelativeDamping;
	std::optional<double>			   mMaxRelativeDamping;
	std::optional<double>			   mDirectionLinearResidual;
	std::optional<RigidProposalStatus> mLastValidProposal;
	std::optional<RigidProposalStatus> mLastInvalidProposal;
	std::vector<RigidNewtonIteration>  mTrace;
};

struct RigidStepResult
{
	RigidStepStatus		 mStatus = RigidStepStatus::NumericalFailure;
	RigidStepDiagnostics mDiagnostics;
	// Populated exactly when the status is Converged.
	std::optional<RigidBodyState> mNextState;
};

struct RigidPrepareResult;

// An immutable snapshot of one body's step. Trials and local increments use world
// axes, with rotation increments applied on the left and translation about the COM.
class FreeRigidPotential
{
  public:
	[[nodiscard]] static RigidPrepareResult Prepare(const RigidBodyProperties &inProperties, const RigidBodyState &inState, RigidStepLoads inLoads, double inStepSize);
	// The default trial is the predicted pose. Derivatives are in a chart centered at inTrial.
	// Empty results report unrepresentable arithmetic; non-finite raw inputs throw.
	[[nodiscard]] std::optional<RigidPotentialEvaluation> Evaluate(const RigidTrial &inTrial) const;
	[[nodiscard]] std::optional<RigidTrial>				  Retract(const RigidTrial &inTrial, Vec3 inTranslation, Vec3 inRotationVector) const;

  private:
	friend RigidStepResult SolvePreparedFreeRigidStep(const FreeRigidPotential &, const RigidNewtonConfig &, RigidTrial);

	FreeRigidPotential(RigidBodyState inState, double inStepSize) noexcept : mState(inState), mStepSize(inStepSize) {}
	[[nodiscard]] std::optional<RigidTrial>		RetractWithIncrement(const RigidTrial &inTrial, Vec3 inTranslation, Vec3 inRotationVector, Quat &outIncrement) const;
	[[nodiscard]] double						EnergyChange(const RigidTrial &inBefore, const RigidTrial &inAfter, const Quat &inIncrement) const noexcept;
	[[nodiscard]] Quat							RelativeToStart(const RigidTrial &inTrial) const;
	[[nodiscard]] std::optional<RigidBodyState> Reconstruct(const RigidTrial &inTrial, const Quat &inRelative) const;

	RigidBodyState mState;
	double		   mStepSize;
	double		   mTranslationScale = 0;
	double		   mRotationScale = 0;
	Vec3		   mPredictedDisplacement;
	Quat		   mPredictedRelativeBody;
	Mat3		   mPredictedRelativeWorld;
	Mat3		   mWeightedSecondMoment;
	Vec3		   mTorqueWorld;
};

struct RigidPrepareResult
{
	// Converged denotes successful preparation and a populated potential.
	RigidStepStatus					  mStatus;
	std::optional<FreeRigidPotential> mPotential;
};

[[nodiscard]] RigidStepResult SolvePreparedFreeRigidStep(const FreeRigidPotential &inPotential, const RigidNewtonConfig &inConfig, RigidTrial inInitial = {});
[[nodiscard]] RigidStepResult SolveFreeRigidStep(const RigidBodyProperties &inProperties, const RigidBodyState &inState, RigidStepLoads inLoads, double inStepSize, const RigidNewtonConfig &inConfig = {});
} // namespace HibikiPhysics
