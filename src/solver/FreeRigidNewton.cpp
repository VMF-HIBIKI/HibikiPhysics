#include <HibikiPhysics/FreeRigidStep.h>
#include "../math/SmallLinearAlgebra.h"
#include "RigidNewtonConfigValidation.h"
#include <format>
#include <stdexcept>
#include <utility>

namespace HibikiPhysics
{
void Detail::ValidateRigidNewtonConfig(const RigidNewtonConfig &inConfig, std::string_view inContext)
{
	const auto require = [&](bool inValid, std::string_view inField)
	{
		if (!inValid)
			throw std::invalid_argument(std::format("Invalid {}.{}", inContext, inField));
	};
	require(std::isfinite(inConfig.mGradientTolerance) && inConfig.mGradientTolerance > 0, "mGradientTolerance");
	require(inConfig.mArmijo > 0 && inConfig.mArmijo < 0.5, "mArmijo");
	require(inConfig.mShrink > 0 && inConfig.mShrink < 1, "mShrink");
	require(inConfig.mMinAlpha > 0 && inConfig.mMinAlpha <= 1, "mMinAlpha");
	require(std::isfinite(inConfig.mInitialRelativeDamping) && inConfig.mInitialRelativeDamping > 0, "mInitialRelativeDamping");
	require(std::isfinite(inConfig.mDampingGrowth) && inConfig.mDampingGrowth > 1, "mDampingGrowth");
}

namespace
{
using namespace Detail;

bool InRotationDomain(const Quat &inRelative) noexcept
{
	return std::abs(inRelative.ToWXYZ()[0]) > std::sqrt(Epsilon);
}

struct BlockDirection
{
	Vec3   mStep;
	double mResidual;
};

std::optional<BlockDirection> SolveDirection(const Mat3 &inHessian, Vec3 inGradient, double inScale, double inDamping)
{
	const Mat3	 system = Divide(inHessian, inScale) + Mat3::Diagonal({inDamping, inDamping, inDamping});
	const double scale = MaxAbs(system);
	if (scale == 0 || !IsFinite(system))
		return std::nullopt;
	const Mat3 matrix = Divide(system, scale);
	const auto lower = Cholesky(matrix);
	if (!lower)
		return std::nullopt;
	const Vec3 gradient = Divide(Divide(inGradient, inScale), scale);
	const Vec3 step = SolveLowerTranspose(*lower, SolveLower(*lower, -gradient));
	if (!IsFinite(step))
		return std::nullopt;

	const double residualScale = std::max(InfinityNorm(step), InfinityNorm(gradient));
	if (residualScale == 0)
		return BlockDirection{step, 0};
	const Vec3	 scaledStep = Divide(step, residualScale);
	const Vec3	 scaledGradient = Divide(gradient, residualScale);
	const double residual = InfinityNorm(matrix * scaledStep + scaledGradient) /
							(InfinityNorm(matrix) * InfinityNorm(scaledStep) + InfinityNorm(scaledGradient));
	if (!(residual <= 128 * Epsilon))
		return std::nullopt;
	return BlockDirection{step, residual};
}

bool IsUnchanged(const RigidTrial &inBefore, const RigidTrial &inAfter) noexcept
{
	const Vec3		 shift = inAfter.mPositionOffsetWorld - inBefore.mPositionOffsetWorld;
	const auto		 before = inBefore.mRotationOffsetWorld.ToXYZW();
	const auto		 after = inAfter.mRotationOffsetWorld.ToXYZW();
	const std::array opposite{-after[0], -after[1], -after[2], -after[3]};
	return InfinityNorm(shift) == 0 && (before == after || before == opposite);
}

RigidStepResult Finish(RigidStepDiagnostics inDiagnostics, RigidStepStatus inStatus, std::optional<RigidFailureStage> inStage,
					   std::optional<RigidBodyState> inState = std::nullopt)
{
	inDiagnostics.mStatus = inStatus;
	inDiagnostics.mFailureStage = inStage;
	return {inStatus, std::move(inDiagnostics), inState};
}
} // namespace

RigidStepResult SolvePreparedFreeRigidStep(const FreeRigidPotential &inPotential, const RigidNewtonConfig &inConfig, RigidTrial inInitial)
{
	Detail::ValidateRigidNewtonConfig(inConfig);
	if (!IsFinite(inInitial.mPositionOffsetWorld))
		throw std::invalid_argument("Expected a finite initial trial displacement");

	RigidStepDiagnostics diagnostics;
	diagnostics.mStepSize = inPotential.mStepSize;
	RigidTrial trial = inInitial;
	Quat	   relative = inPotential.RelativeToStart(trial);
	if (!InRotationDomain(relative))
		return Finish(std::move(diagnostics), RigidStepStatus::RotationIncrementLimit, RigidFailureStage::Evaluate);
	auto evaluation = inPotential.Evaluate(trial);
	++diagnostics.mEvaluationCount;
	if (!evaluation)
		return Finish(std::move(diagnostics), RigidStepStatus::NumericalFailure, RigidFailureStage::Evaluate);

	for (;;)
	{
		const auto	&current = *evaluation;
		const double translationResidual = InfinityNorm(current.mTranslationGradient);
		const double rotationResidual = InfinityNorm(current.mRotationGradient);
		const double residual = std::max(translationResidual, rotationResidual);
		if (diagnostics.mIterations == 0)
		{
			diagnostics.mInitialEnergy = current.mEnergy;
			diagnostics.mInitialGradientInfinityNorm = residual;
		}
		diagnostics.mFinalEnergy = current.mEnergy;
		diagnostics.mFinalGradientInfinityNorm = residual;
		diagnostics.mFinalTranslationResidual = translationResidual;
		diagnostics.mFinalRotationResidual = rotationResidual;
		if (residual <= inConfig.mGradientTolerance)
		{
			const double scale = MaxAbs(current.mRotationHessian);
			if (scale == 0 || !Cholesky(Divide(current.mRotationHessian, scale)))
				return Finish(std::move(diagnostics), RigidStepStatus::NonMinimumStationary, RigidFailureStage::Direction);
			// The translation block is the strictly positive constant m / h² checked in Prepare.
			const auto next = inPotential.Reconstruct(trial, relative);
			if (!next)
				return Finish(std::move(diagnostics), RigidStepStatus::NumericalFailure, RigidFailureStage::Reconstruct);
			return Finish(std::move(diagnostics), RigidStepStatus::Converged, std::nullopt, next);
		}
		if (diagnostics.mIterations == inConfig.mMaxIterations)
			return Finish(std::move(diagnostics), RigidStepStatus::IterationLimit, RigidFailureStage::Direction);

		const auto tryStep = [&](Vec3 inTranslation, Vec3 inRotation, double inAlpha, double inSlope, double inDamping, std::size_t inBacktracks)
		{
			Quat	   increment;
			const auto proposal = inPotential.RetractWithIncrement(trial, inAlpha * inTranslation, inAlpha * inRotation, increment);
			if (!proposal)
				return RigidProposalStatus::NonFinite;
			if (IsUnchanged(trial, *proposal))
				return RigidProposalStatus::Unchanged;
			const Quat proposalRelative = inPotential.RelativeToStart(*proposal);
			if (!InRotationDomain(proposalRelative))
				return RigidProposalStatus::RotationIncrementLimit;
			const auto proposed = inPotential.Evaluate(*proposal);
			++diagnostics.mEvaluationCount;
			const double change = inPotential.EnergyChange(trial, *proposal, increment);
			if (!proposed || !std::isfinite(change))
				return RigidProposalStatus::NonFinite;
			if (change > inConfig.mArmijo * inAlpha * inSlope)
				return RigidProposalStatus::ArmijoRejected;

			if (inConfig.mRecordTrace)
				diagnostics.mTrace.push_back({current.mEnergy, proposed->mEnergy, change, inSlope, inAlpha, residual, inDamping, inBacktracks});
			diagnostics.mLastTranslationIncrementNorm = (proposal->mPositionOffsetWorld - trial.mPositionOffsetWorld).Length();
			const auto [w, x, y, z] = increment.ToWXYZ();
			diagnostics.mLastRotationIncrementNorm = 2 * std::atan2(std::hypot(x, y, z), std::abs(w));
			trial = *proposal;
			relative = proposalRelative;
			evaluation = proposed;
			++diagnostics.mIterations;
			return RigidProposalStatus::Accepted;
		};

		double							   damping = 0;
		bool							   accepted = false;
		std::optional<RigidProposalStatus> rejection;
		for (std::size_t retries = 0;; ++retries)
		{
			if (retries > 0)
			{
				damping = retries == 1 ? inConfig.mInitialRelativeDamping : damping * inConfig.mDampingGrowth;
				if (!std::isfinite(damping))
					break;
				++diagnostics.mDampingRetries;
			}
			diagnostics.mLastRelativeDamping = damping;
			diagnostics.mMaxRelativeDamping = std::max(diagnostics.mMaxRelativeDamping.value_or(0), damping);
			const auto translation = SolveDirection(current.mTranslationHessian, current.mTranslationGradient, inPotential.mTranslationScale, damping);
			const auto rotation = SolveDirection(current.mRotationHessian, current.mRotationGradient, inPotential.mRotationScale, damping);
			if (translation && rotation)
			{
				const double slope = current.mTranslationGradient.Dot(translation->mStep) + current.mRotationGradient.Dot(rotation->mStep);
				diagnostics.mDirectionLinearResidual = std::max(translation->mResidual, rotation->mResidual);
				if (std::isfinite(slope) && slope < 0)
				{
					diagnostics.mLastSlope = slope;
					double alpha = 1;
					for (std::size_t backtracks = 0;; ++backtracks)
					{
						if (backtracks > 0)
							++diagnostics.mBacktracks;
						diagnostics.mLastAlpha = alpha;
						const auto reason = tryStep(translation->mStep, rotation->mStep, alpha, slope, damping, backtracks);
						if (reason == RigidProposalStatus::Accepted || reason == RigidProposalStatus::ArmijoRejected)
							diagnostics.mLastValidProposal = reason;
						else
							diagnostics.mLastInvalidProposal = reason;
						if (reason == RigidProposalStatus::Accepted)
						{
							accepted = true;
							break;
						}
						// A mix of failure reasons uses the generic line-search status.
						rejection = !rejection || rejection == reason ? reason : RigidProposalStatus::ArmijoRejected;
						if (reason == RigidProposalStatus::NonFinite)
							++diagnostics.mNonFiniteTrials;
						const double scaled = alpha * inConfig.mShrink;
						if (backtracks == inConfig.mMaxBacktracks || scaled < inConfig.mMinAlpha || scaled == alpha)
							break;
						alpha = scaled;
					}
				}
			}
			if (accepted || retries == inConfig.mMaxDampingRetries)
				break;
		}
		if (accepted)
			continue;
		if (!rejection)
			return Finish(std::move(diagnostics), RigidStepStatus::FactorizationFailed, RigidFailureStage::Direction);
		if (rejection == RigidProposalStatus::Unchanged)
			return Finish(std::move(diagnostics), RigidStepStatus::Stagnation, RigidFailureStage::Search);
		if (rejection == RigidProposalStatus::RotationIncrementLimit)
			return Finish(std::move(diagnostics), RigidStepStatus::RotationIncrementLimit, RigidFailureStage::Search);
		if (rejection == RigidProposalStatus::NonFinite)
			return Finish(std::move(diagnostics), RigidStepStatus::NumericalFailure, RigidFailureStage::Search);
		return Finish(std::move(diagnostics), RigidStepStatus::LineSearchFailed, RigidFailureStage::Search);
	}
}

RigidStepResult SolveFreeRigidStep(const RigidBodyProperties &inProperties, const RigidBodyState &inState, RigidStepLoads inLoads, double inStepSize, const RigidNewtonConfig &inConfig)
{
	const auto prepared = FreeRigidPotential::Prepare(inProperties, inState, inLoads, inStepSize);
	if (prepared.mPotential)
		return SolvePreparedFreeRigidStep(*prepared.mPotential, inConfig);
	Detail::ValidateRigidNewtonConfig(inConfig);
	RigidStepDiagnostics diagnostics;
	diagnostics.mStepSize = inStepSize;
	return Finish(std::move(diagnostics), prepared.mStatus, RigidFailureStage::Prepare);
}
} // namespace HibikiPhysics
