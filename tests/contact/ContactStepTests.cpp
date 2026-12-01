#include "ContactFixture.h"
#include <format>

namespace
{
using namespace ContactTest;

TEST(ContactStep, RotatedBasisLoadReversalReleaseAndFormation)
{
	Transform						 pose({0, 0, -0.001}, {});
	auto							 samples = Supports(1, pose);
	std::vector<ContactHistoryEntry> history;
	double							 path = 0, peak = 0;
	const auto						 initial = pose;
	for (int i = 0; i < 100; ++i)
	{
		const double push = i < 50 ? 4 : -4;
		const double angle = 0.05 * i;
		samples[0].mTangentsWorld = {Vec3{std::cos(angle), std::sin(angle), 0}, Vec3{-std::sin(angle), std::cos(angle), 0}};
		samples[0].mStartPointWorld = pose.GetPosition();
		samples[0].mStartGap = pose.GetPosition().mZ;
		auto input = Step(pose, samples, {push, 0, -10});
		input.mHistory = history;
		const auto result = SolveContact(input);
		ASSERT_TRUE(result.mSolution);
		const auto &p = result.mSolution->mContacts.front();
		EXPECT_EQ(p.mState, ContactState::Sticking);
		EXPECT_NEAR(p.mTangentForceWorld.mX, -push, 1e-7);
		const double slip = std::hypot(p.mSlip[0], p.mSlip[1]);
		path += slip;
		peak = std::max(peak, slip);
		history = result.mSolution->mHistory;
		pose = result.mSolution->mPose;
	}
	EXPECT_LT(peak, 1e-9);
	EXPECT_LT(path, 1e-7);
	EXPECT_LT((pose.GetPosition() - initial.GetPosition()).Length(), 1e-7);
	RecordProperty("accumulated_slip_m", std::format("{:.9g}", path));
	RecordProperty("peak_slip_m", std::format("{:.9g}", peak));
	auto pull = Step(pose, samples, {0, 0, 30});
	pull.mHistory = history;
	const auto released = SolveContact(pull);
	ASSERT_TRUE(released.mSolution);
	EXPECT_TRUE(released.mSolution->mHistory.empty());
	EXPECT_EQ(released.mDiagnostics.mReleased, (std::vector<std::uint64_t>{11}));
	EXPECT_EQ(released.mSolution->mContacts[0].mState, ContactState::Released);
	EXPECT_EQ(released.mSolution->mContacts[0].mTangentForceWorld.Length(), 0);
	pose = released.mSolution->mPose;
	samples = Supports(1, pose);
	ASSERT_GT(samples[0].mStartGap, 0);
	const auto pressed = SolveContact(Step(pose, samples, {2, 0, -60}));
	ASSERT_TRUE(pressed.mSolution);
	EXPECT_GT(pressed.mDiagnostics.mOuterIterations, 1u);
	EXPECT_EQ(pressed.mSolution->mContacts[0].mState, ContactState::Sticking);
	EXPECT_NEAR(pressed.mSolution->mContacts[0].mTangentForceWorld.mX, -2, 1e-7);
	EXPECT_EQ(pressed.mDiagnostics.mFormed, (std::vector<std::uint64_t>{11}));
}

TEST(ContactStep, NewFeatureAtOuterBoundaryAndInclinedSupport)
{
	const Transform pose({0, 0, -0.001}, {});
	auto			samples = Supports(1, pose);
	const auto		frame = ToQuat(Exp({0, 0.2, 0}));
	auto		   &s = samples[0];
	s.mNormalWorld = frame.Rotate({0, 0, 1});
	s.mTangentsWorld = {frame.Rotate({1, 0, 0}), frame.Rotate({0, 1, 0})};
	auto		input = Step(pose, {}, {0, 0, -10 / std::cos(0.2)});
	std::size_t calls = 0;
	input.mRefreshSamples = [&](const Transform &)
	{ return ++calls == 1 ? std::vector<ContactSample>{} : samples; };
	const auto result = SolveContact(input);
	ASSERT_TRUE(result.mSolution);
	EXPECT_GE(calls, 3u);
	EXPECT_EQ(result.mSolution->mContacts[0].mState, ContactState::Sticking);
	EXPECT_LT((result.mSolution->mPose.GetPosition() - pose.GetPosition()).Length(), 1e-8);
	const auto history = result.mSolution->mHistory;
	input.mHistory = history;
	calls = 0;
	input.mRefreshSamples = [&](const Transform &)
	{ return ++calls == 1 ? samples : std::vector<ContactSample>{}; };
	const auto removed = SolveContact(input);
	ASSERT_TRUE(removed.mSolution);
	EXPECT_TRUE(removed.mSolution->mContacts.empty());
	EXPECT_EQ(removed.mDiagnostics.mReleased, (std::vector<std::uint64_t>{11}));
	EXPECT_LT(removed.mSolution->mPose.GetPosition().mZ, pose.GetPosition().mZ);
}

TEST(ContactStep, BoundaryRetryAndTransactionalFailures)
{
	const Transform pose({0, 0, -0.001}, {});
	const auto		samples = Supports(1, pose);
	const auto		boundary = SolveContact(Step(pose, samples, {5, 0, -10}));
	ASSERT_TRUE(boundary.mSolution);
	const auto history = boundary.mSolution->mHistory;
	auto	   input = Step(pose, samples, {6, 0, -10});
	input.mHistory = history;
	ContactSolveOptions o;
	o.mRecordTrace = true;
	o.mMaxBacktracks = 0;
	o.mMaxDampingRetries = 0;
	o.mMaxBranchRetries = 0;
	const auto failed = SolveContact(input, o);
	EXPECT_EQ(failed.mStatus, ContactSolveStatus::LineSearchFailed);
	EXPECT_EQ(failed.mDiagnostics.mFailureStage, ContactStage::Search);
	EXPECT_FALSE(failed.mSolution);
	o.mMaxBranchRetries = 1;
	const auto result = SolveContact(input, o);
	ASSERT_TRUE(result.mSolution);
	EXPECT_EQ(result.mSolution->mContacts[0].mState, ContactState::Sliding);
	ASSERT_EQ(result.mDiagnostics.mRetryTrace.size(), 1u);
	EXPECT_EQ(result.mDiagnostics.mRetryTrace[0].mTo, ContactBranch::BoundaryExterior);
	EXPECT_EQ(result.mDiagnostics.mRetryTrace[0].mFeatureId, 11u);
	EXPECT_NEAR(result.mSolution->mPose.GetPosition().mX, 0.0001, 1e-10);
	for (const auto &it : result.mDiagnostics.mTrace)
		EXPECT_GE(it.mActualDecrease, 2 * o.mArmijo * it.mAlpha * it.mMeritBefore);
	EXPECT_NEAR(history.front().mLambda[0], 5.0, 1e-12);
	o.mMaxInnerIterations = 0;
	EXPECT_EQ(SolveContact(input, o).mStatus, ContactSolveStatus::InnerIterationLimit);
	o = {};
	o.mMaxOuterIterations = 1;
	input.mInitialPose = Transform({0, 0, 0.001}, {});
	const auto outer = SolveContact(input, o);
	EXPECT_EQ(outer.mStatus, ContactSolveStatus::OuterIterationLimit);
	EXPECT_FALSE(outer.mSolution);
}
TEST(ContactStep, DampedDescentAndStagnation)
{
	auto points = Supports(1, {});
	points[0].mStiffness = 0;
	auto input = Step({}, points, {});
	input.mSmoothPotential = [](const Transform &pose)
	{
		const double x = pose.GetPosition().mX;
		return RigidPotentialEvaluation{0.25 * x * x * x * x + 0.05 * x * x - x, {x * x * x + 0.1 * x - 1, 0, 0}, {}, Mat3::Diagonal({3 * x * x + 0.1, 1, 1}), {}, Mat3::Identity()};
	};
	ContactSolveOptions o;
	o.mMaxBacktracks = 0;
	o.mRecordTrace = true;
	const auto result = SolveContact(input, o);
	ASSERT_TRUE(result.mSolution);
	EXPECT_GT(result.mDiagnostics.mDampingRetries, 0u);
	for (const auto &it : result.mDiagnostics.mTrace)
	{
		EXPECT_GT(it.mPredictedDecrease, 0);
		const double predicted = it.mDamping > 0 ? it.mPredictedDecrease : 2 * it.mMeritBefore * it.mAlpha;
		EXPECT_GE(it.mActualDecrease, o.mArmijo * predicted);
	}
	o.mIncrementTolerance = 1e6;
	const auto stalled = SolveContact(input, o);
	EXPECT_EQ(stalled.mStatus, ContactSolveStatus::Stagnation);
	EXPECT_FALSE(stalled.mSolution);
}
TEST(ContactStep, SmoothObjectiveNonFiniteTrialsAndInputValidation)
{
	const Transform pose({0, 0, -0.001}, {});
	auto			samples = Supports(1, pose);
	samples[0].mFrictionCoefficient = 0;
	auto	   input = Step(pose, samples, {3, 0, -10});
	const auto smooth = input.mSmoothPotential;
	bool	   reject = true;
	input.mSmoothPotential = [&](const Transform &q) -> std::optional<RigidPotentialEvaluation>
	{
		if (reject && q.GetPosition().mX > 0.0002)
		{
			reject = false;
			return {};
		}
		return smooth(q);
	};
	ContactSolveOptions o;
	o.mRecordTrace = true;
	const auto result = SolveContact(input, o);
	ASSERT_TRUE(result.mSolution);
	EXPECT_EQ(result.mDiagnostics.mNonFiniteTrials, 1u);
	EXPECT_EQ(result.mSolution->mContacts[0].mState, ContactState::Frictionless);
	for (const auto &it : result.mDiagnostics.mTrace)
	{
		EXPECT_EQ(it.mDirection, ContactDirection::SmoothNewton);
		EXPECT_GE(it.mActualDecrease, o.mArmijo * it.mPredictedDecrease);
	}
	samples[0].mStartGap = std::numeric_limits<double>::quiet_NaN();
	auto bad = SolveContact(input);
	EXPECT_EQ(bad.mStatus, ContactSolveStatus::InvalidInput);
	EXPECT_EQ(bad.mDiagnostics.mFeatureId, 11u);
	EXPECT_FALSE(bad.mSolution);
	samples[0].mStartGap = -0.001;
	samples[0].mTangentsWorld[1] = {1, 0, 0};
	EXPECT_EQ(SolveContact(input).mStatus, ContactSolveStatus::InvalidInput);
	input.mSamples = {};
	input.mSmoothPotential = [](const Transform &) -> std::optional<RigidPotentialEvaluation>
	{ return {}; };
	EXPECT_EQ(SolveContact(input).mStatus, ContactSolveStatus::NumericalFailure);
}
TEST(ContactStep, RefreshRejectsStaleDiskAndReusedMaterialIdentity)
{
	const Transform pose({0, 0, -0.001}, {});
	auto			samples = Supports(1, pose);
	const auto		baseline = SolveContact(Step(pose, samples, {4, 0, -10}));
	ASSERT_TRUE(baseline.mSolution);
	const auto history = baseline.mSolution->mHistory;
	auto	   input = Step(pose, {}, {4, 0, -10});
	input.mHistory = history;
	std::size_t calls = 0;
	input.mRefreshSamples = [&](const Transform &)
	{
		auto refreshed = samples;
		if (++calls > 1)
			refreshed[0].mFrictionCoefficient = 0.1;
		return refreshed;
	};
	ContactSolveOptions o;
	o.mMaxOuterIterations = 1;
	const auto stale = SolveContact(input, o);
	EXPECT_EQ(stale.mStatus, ContactSolveStatus::OuterIterationLimit);
	EXPECT_FALSE(stale.mSolution);
	ASSERT_EQ(stale.mDiagnostics.mPoints.size(), 1u);
	EXPECT_NEAR(stale.mDiagnostics.mPoints[0].mDiskExcess, 3, 1e-7);
	calls = 0;
	const auto fresh = SolveContact(input);
	ASSERT_TRUE(fresh.mSolution);
	EXPECT_EQ(fresh.mSolution->mContacts[0].mState, ContactState::Sliding);
	EXPECT_NEAR(fresh.mSolution->mPose.GetPosition().mX, 3 / Stiffness, 1e-10);
	samples[0].mLocalAnchor = {0.1, 0, 0};
	samples[0].mStartPointWorld = pose.TransformPoint(samples[0].mLocalAnchor);
	input = Step(pose, samples, {4, 0, -10});
	input.mHistory = history;
	o = {};
	o.mMaxInnerIterations = 0;
	const auto changed = SolveContact(input, o);
	ASSERT_EQ(changed.mStatus, ContactSolveStatus::InnerIterationLimit);
	ASSERT_EQ(changed.mDiagnostics.mPoints.size(), 1u);
	EXPECT_EQ(changed.mDiagnostics.mPoints[0].mLambda, ContactPair{});
	o = {};
	o.mMaxSvdSweeps = 1;
	const auto unfactored = SolveContact(input, o);
	EXPECT_EQ(unfactored.mStatus, ContactSolveStatus::NumericalFailure);
	EXPECT_EQ(unfactored.mDiagnostics.mFailureStage, ContactStage::Linear);
	EXPECT_FALSE(unfactored.mSolution);
}

TEST(ContactStep, ZeroRadiusAcceptsLargeFiniteRhoAndPreservesSlip)
{
	ContactSample sample;
	sample.mStartGap = 1;
	auto input = Step({}, std::span(&sample, 1), {});
	input.mInitialPose = Transform({2, 0, 0}, {});
	input.mSmoothPotential = [](const Transform &)
	{ return RigidPotentialEvaluation{}; };
	for (const double rho : {1.0, 1e308})
	{
		sample.mRho = rho;
		const auto result = SolveContact(input);
		ASSERT_EQ(result.mStatus, ContactSolveStatus::Converged);
		ASSERT_TRUE(result.mSolution);
		ASSERT_EQ(result.mSolution->mContacts.size(), 1u);
		const auto &point = result.mSolution->mContacts.front();
		EXPECT_EQ(point.mBranch, ContactBranch::ZeroRadius);
		EXPECT_EQ(point.mState, ContactState::Separated);
		EXPECT_EQ(point.mSlip, (ContactPair{2, 0}));
		EXPECT_EQ(point.mLambda, ContactPair{});
		EXPECT_EQ(point.mProjectionResidual, 0);
		EXPECT_EQ((result.mSolution->mPose.GetPosition() - input.mInitialPose.GetPosition()).Length(), 0);
	}
}

TEST(ContactStep, UnsatisfiedLinearResidualReportsLinearStageWithoutSearch)
{
	auto input = Step({}, {}, {});
	input.mSmoothPotential = [](const Transform &pose)
	{
		RigidPotentialEvaluation value{};
		value.mEnergy = pose.GetPosition().mX;
		value.mTranslationGradient = {1, 0, 0};
		return value;
	};
	ContactSolveOptions options;
	options.mMaxDampingRetries = 0;
	for (const bool trace : {false, true})
	{
		options.mRecordTrace = trace;
		const auto result = SolveContact(input, options);
		EXPECT_EQ(result.mStatus, ContactSolveStatus::NumericalFailure);
		EXPECT_FALSE(result.mSolution);
		EXPECT_EQ(result.mDiagnostics.mFailureStage, ContactStage::Linear);
		EXPECT_EQ(result.mDiagnostics.mEvaluations, 1u);
		EXPECT_EQ(result.mDiagnostics.mBacktracks, 0u);
		if (trace)
		{
			ASSERT_EQ(result.mDiagnostics.mAttempts.size(), 1u);
			EXPECT_EQ(result.mDiagnostics.mAttempts.front().mStatus, ContactAttemptStatus::LinearResidual);
		}
	}
}

class Replacement final : public ContactSolver
{
  public:
	ContactSolveResult Solve(const ContactStepInput &, const ContactSolveOptions &) const override { return {}; }
};
TEST(ContactStep, CapabilityReplacementAndIndependentScopes)
{
	CapabilityConfig config;
	config.Add(SemismoothContactSolverPlugin());
	const ContactSolver *a = nullptr;
	const ContactSolver *b = nullptr;
	auto				 capture = [&](const ContactSolver &s)
	{ a = &s; };
	auto	   one = MakePlugin(capture, ContactSolverSlot());
	const auto scope = config.Mount(one);
	b = a;
	const auto second = config.Mount(one);
	EXPECT_NE(a, b);
	Replacement replacement;
	config.Replace(ContactSolverSlot().Borrow("test.replacement", replacement));
	const auto third = config.Mount(one);
	EXPECT_EQ(a, &replacement);
	EXPECT_EQ(b->Solve({}).mStatus, ContactSolveStatus::InvalidInput);
}
} // namespace
