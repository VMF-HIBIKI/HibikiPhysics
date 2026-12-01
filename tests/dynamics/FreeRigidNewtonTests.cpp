#include <HibikiPhysics/FreeRigidStep.h>
#include <gtest/gtest.h>
#include <format>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace
{
using namespace HibikiPhysics;

void ExpectSameState(const RigidBodyState &actual, const RigidBodyState &expected)
{
	EXPECT_EQ((actual.GetComPose().GetPosition() - expected.GetComPose().GetPosition()).Length(), 0);
	EXPECT_EQ(actual.GetComPose().GetRotation().ToXYZW(), expected.GetComPose().GetRotation().ToXYZW());
	EXPECT_EQ((actual.GetLinearVelocityWorld() - expected.GetLinearVelocityWorld()).Length(), 0);
	EXPECT_EQ((actual.GetAngularVelocityBody() - expected.GetAngularVelocityBody()).Length(), 0);
}

void ExpectFailure(const RigidStepResult &result, RigidStepStatus status, RigidFailureStage stage)
{
	EXPECT_EQ(result.mStatus, status);
	EXPECT_EQ(result.mDiagnostics.mStatus, status);
	EXPECT_EQ(result.mDiagnostics.mFailureStage, stage);
	EXPECT_FALSE(result.mNextState);
}

void ExpectArmijo(const RigidStepResult &result, const RigidNewtonConfig &config)
{
	EXPECT_EQ(result.mDiagnostics.mIterations, result.mDiagnostics.mTrace.size());
	for (const auto &entry : result.mDiagnostics.mTrace)
	{
		EXPECT_LT(entry.mSlope, 0);
		EXPECT_LE(entry.mEnergyChange, config.mArmijo * entry.mAlpha * entry.mSlope);
		EXPECT_LE(entry.mEnergyAfter, entry.mEnergyBefore + 16 * std::numeric_limits<double>::epsilon() * std::max(1., std::abs(entry.mEnergyBefore)));
	}
}

TEST(FreeRigidNewton, ConvergesFromPredictionAndWarmStartWithinTenCorrections)
{
	const RigidBodyProperties body(3, {}, Mat3::Diagonal({0.545, 1.1225, 1.4225}));
	const auto				  state = RigidBodyState::FromWorldKinematics({{1, -2, 3}, ToQuat(Exp({0.3, 0.4, -0.1}))}, {2, -3, 1}, {1.1, -0.8, 1.4});
	const RigidStepLoads	  loads{{0, -9.81, 0}, {2, 0.5, -3}, {0.8, -1.3, 0.2}};
	RigidNewtonConfig		  config;
	config.mRecordTrace = true;
	std::size_t maxIterations = 0;
	double		maxResidual = 0;
	for (double h : {1. / 60, 1. / 120})
	{
		const auto free = SolveFreeRigidStep(body, state, {}, h, config);
		ASSERT_TRUE(free.mNextState);
		EXPECT_EQ(free.mDiagnostics.mIterations, 0);
		EXPECT_EQ(free.mDiagnostics.mEvaluationCount, 1);
		EXPECT_EQ(free.mDiagnostics.mInitialGradientInfinityNorm, 0);
		EXPECT_FALSE(free.mDiagnostics.mLastAlpha);
		const auto target = FreeRigidPotential::Prepare(body, state, loads, h);
		ASSERT_TRUE(target.mPotential);
		const RigidTrial warm{{1.2, -0.4, 0.6}, ToQuat(Exp({0.22, -0.19, 0.3}))};
		const auto		 normal = SolveFreeRigidStep(body, state, loads, h, config);
		const auto		 restarted = SolvePreparedFreeRigidStep(*target.mPotential, config, warm);
		for (const auto *result : {&normal, &restarted})
		{
			ASSERT_TRUE(result->mNextState);
			EXPECT_EQ(result->mStatus, RigidStepStatus::Converged);
			EXPECT_FALSE(result->mDiagnostics.mFailureStage);
			EXPECT_GT(result->mDiagnostics.mIterations, 0);
			EXPECT_LE(result->mDiagnostics.mIterations, 10);
			ASSERT_TRUE(result->mDiagnostics.mFinalGradientInfinityNorm);
			EXPECT_LE(*result->mDiagnostics.mFinalGradientInfinityNorm, 1e-10);
			maxResidual = std::max(maxResidual, *result->mDiagnostics.mFinalGradientInfinityNorm);
			maxIterations = std::max(maxIterations, result->mDiagnostics.mIterations);
			ExpectArmijo(*result, config);
		}
		auto last = config;
		last.mMaxIterations = normal.mDiagnostics.mIterations;
		EXPECT_EQ(SolveFreeRigidStep(body, state, loads, h, last).mStatus, RigidStepStatus::Converged);
		--last.mMaxIterations;
		ExpectFailure(SolveFreeRigidStep(body, state, loads, h, last), RigidStepStatus::IterationLimit, RigidFailureStage::Direction);
	}
	RecordProperty("max_iterations", static_cast<int>(maxIterations));
	RecordProperty("max_final_residual", std::format("{:.15g}", maxResidual));
}

TEST(FreeRigidNewton, BacktracksAndRegularizesOriginalObjective)
{
	const RigidBodyProperties body(1, {}, Mat3::Identity());
	const auto				  state = RigidBodyState::FromWorldKinematics({}, {}, {});
	const auto				  target = FreeRigidPotential::Prepare(body, state, {}, 1);
	ASSERT_TRUE(target.mPotential);
	RigidNewtonConfig config;
	config.mRecordTrace = true;
	const RigidTrial steep{{}, Quat::FromAxisAngle({0, 0, 1}, 1.26)};
	const auto		 backtracked = SolvePreparedFreeRigidStep(*target.mPotential, config, steep);
	ASSERT_TRUE(backtracked.mNextState);
	EXPECT_GT(backtracked.mDiagnostics.mBacktracks, 0);
	ExpectArmijo(backtracked, config);
	const RigidTrial indefinite{{}, Quat::FromAxisAngle({0, 0, 1}, 2)};
	const auto		 regularized = SolvePreparedFreeRigidStep(*target.mPotential, config, indefinite);
	ASSERT_TRUE(regularized.mNextState);
	EXPECT_GT(regularized.mDiagnostics.mDampingRetries, 0);
	EXPECT_GT(regularized.mDiagnostics.mMaxRelativeDamping, 0);
	ExpectArmijo(regularized, config);
}

TEST(FreeRigidNewton, FailuresPreserveInputsAndWithholdCandidates)
{
	const RigidBodyProperties body(1, {}, Mat3::Identity());
	const auto				  state = RigidBodyState::FromWorldKinematics({{1, -2, 4}, {}}, {1, 2, 3}, {0, 0, 1});
	const auto				  before = state;
	const auto				  target = FreeRigidPotential::Prepare(body, state, {}, 1);
	ASSERT_TRUE(target.mPotential);
	RigidNewtonConfig config;
	config.mMaxIterations = 0;
	const RigidTrial steep{{}, Quat::FromAxisAngle({0, 0, 1}, 1.26)};
	const auto		 repeat = SolveFreeRigidStep(body, state, {}, 1);
	ASSERT_TRUE(repeat.mNextState);
	const auto unchanged = [&]
	{
		ExpectSameState(state, before);
		const auto again = SolveFreeRigidStep(body, state, {}, 1);
		ASSERT_TRUE(again.mNextState);
		ExpectSameState(*again.mNextState, *repeat.mNextState);
	};
	ExpectFailure(SolvePreparedFreeRigidStep(*target.mPotential, config, steep), RigidStepStatus::IterationLimit, RigidFailureStage::Direction);
	unchanged();
	config.mMaxIterations = 32;
	config.mMaxDampingRetries = 0;
	config.mMaxBacktracks = 0;
	ExpectFailure(SolvePreparedFreeRigidStep(*target.mPotential, config, steep), RigidStepStatus::LineSearchFailed, RigidFailureStage::Search);
	unchanged();
	ExpectFailure(SolvePreparedFreeRigidStep(*target.mPotential, config, {{}, Quat::FromAxisAngle({0, 0, 1}, 2)}), RigidStepStatus::FactorizationFailed, RigidFailureStage::Direction);
	unchanged();
	const auto halfTurn = Quat::FromWXYZ({0, 0, 0, 1});
	ExpectFailure(SolvePreparedFreeRigidStep(*target.mPotential, config, {{}, halfTurn}), RigidStepStatus::NonMinimumStationary, RigidFailureStage::Direction);
	unchanged();
	const auto limit = halfTurn * repeat.mNextState->GetComPose().GetRotation().Inverse();
	ExpectFailure(SolvePreparedFreeRigidStep(*target.mPotential, config, {{}, limit}), RigidStepStatus::RotationIncrementLimit, RigidFailureStage::Evaluate);
	unchanged();
	const auto numerical = SolveFreeRigidStep(body, state, {}, 1e-200, config);
	ExpectFailure(numerical, RigidStepStatus::NumericalFailure, RigidFailureStage::Prepare);
	EXPECT_FALSE(numerical.mDiagnostics.mInitialEnergy);
	unchanged();
	const auto impossibleEnergy = SolvePreparedFreeRigidStep(*target.mPotential, config, {{std::numeric_limits<double>::max(), 0, 0}, {}});
	ExpectFailure(impossibleEnergy, RigidStepStatus::NumericalFailure, RigidFailureStage::Evaluate);
	unchanged();

	// For the sphere the full Newton angle is theta - tan(theta). Force
	// that proposal to the start-relative half turn while the initial point is admissible.
	const auto rest = RigidBodyState::FromWorldKinematics({}, {}, {});
	const auto restTarget = FreeRigidPotential::Prepare(body, rest, {}, 1);
	ASSERT_TRUE(restTarget.mPotential);
	double low = 1.2, high = 1.5;
	for (int i = 0; i < 48; ++i)
	{
		const double mid = 0.5 * (low + high);
		if (std::tan(mid) - mid < std::numbers::pi)
			low = mid;
		else
			high = mid;
	}
	const auto searchLimit = SolvePreparedFreeRigidStep(*restTarget.mPotential, config, {{}, Quat::FromAxisAngle({0, 0, 1}, 0.5 * (low + high))});
	ExpectFailure(searchLimit, RigidStepStatus::RotationIncrementLimit, RigidFailureStage::Search);
	EXPECT_EQ(searchLimit.mDiagnostics.mLastInvalidProposal, RigidProposalStatus::RotationIncrementLimit);
	ExpectSameState(rest, RigidBodyState::FromWorldKinematics({}, {}, {}));
	config.mMaxDampingRetries = 1;
	config.mInitialRelativeDamping = 1e20;
	ExpectFailure(SolvePreparedFreeRigidStep(*target.mPotential, config, {{1, 0, 0}, halfTurn}), RigidStepStatus::Stagnation, RigidFailureStage::Search);
	unchanged();
}

TEST(FreeRigidNewton, ValidatesConfigurationWithZeroBudgetsAllowed)
{
	const RigidBodyProperties body(1, {}, Mat3::Identity());
	const auto				  state = RigidBodyState::FromWorldKinematics({}, {}, {});
	for (const auto member : {&RigidNewtonConfig::mGradientTolerance, &RigidNewtonConfig::mArmijo, &RigidNewtonConfig::mShrink,
							  &RigidNewtonConfig::mMinAlpha, &RigidNewtonConfig::mInitialRelativeDamping, &RigidNewtonConfig::mDampingGrowth})
	{
		for (double value : {-1., std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
		{
			RigidNewtonConfig config;
			config.*member = value;
			EXPECT_THROW((void)SolveFreeRigidStep(body, state, {}, 1, config), std::invalid_argument);
		}
	}
	RigidNewtonConfig zero;
	zero.mMaxIterations = zero.mMaxDampingRetries = zero.mMaxBacktracks = 0;
	EXPECT_TRUE(SolveFreeRigidStep(body, state, {}, 1, zero).mNextState);
}
} // namespace
