#pragma once

#include <HibikiPhysics/FreeRigidStep.h>
#include <HibikiPhysics/Plugin.h>
#include <cstdint>
#include <functional>
#include <limits>
#include <span>
#include <string>

namespace HibikiPhysics
{
using ContactPair = std::array<double, 2>;

// One material point against a fixed plane. The anchor is relative to the body COM.
// The world frame is orthonormal and right handed (t0 x t1 = n).
struct ContactSample
{
	std::uint64_t		mFeatureId = 0;
	Vec3				mLocalAnchor, mStartPointWorld;
	Vec3				mNormalWorld{0, 0, 1};
	std::array<Vec3, 2> mTangentsWorld{{{1, 0, 0}, {0, 1, 0}}};
	double				mStartGap = 0;	// m, negative in penetration
	double				mStiffness = 0; // N/m, includes the quadrature weight
	double				mFrictionCoefficient = 0;
	double				mRho = 1; // N/m
};
enum class ContactBranch
{
	Interior,
	Exterior,
	BoundaryInterior,
	BoundaryExterior,
	ZeroRadius
};
enum class ContactState
{
	Undetermined,
	Sticking,
	Sliding,
	Released,
	Separated,
	Frictionless
};
struct ContactHistoryEntry
{
	std::uint64_t		mFeatureId;
	Vec3				mLocalAnchor, mNormalWorld;
	std::array<Vec3, 2> mTangentsWorld;
	double				mNormalLoad;
	ContactPair			mLambda; // resistance in the stored tangent basis, N
	ContactBranch		mBranch;
};
struct ContactStepInput
{
	// Both positions are world COM positions. Solve borrows the input spans synchronously.
	Transform							 mStartPose, mInitialPose;
	std::span<const ContactSample>		 mSamples;
	std::span<const ContactHistoryEntry> mHistory;
	// Derivatives in a world-axis chart centered at the supplied absolute COM pose.
	std::function<std::optional<RigidPotentialEvaluation>(const Transform &)> mSmoothPotential;
	// Samples returned at outer boundaries still describe the same step-start material points.
	std::function<std::vector<ContactSample>(const Transform &)> mRefreshSamples;
};
struct ContactSolveOptions
{
	double		mForceScale = 10, mLengthScale = 0.1, mAngleScale = 1; // N, m, rad
	double		mResidualTolerance = 1e-8;							   // dimensionless force, torque and per-disk residuals
	double		mSlipTolerance = 1e-9, mAnchorTolerance = 1e-9;		   // m
	double		mForceTolerance = 1e-7, mLoadAbsoluteTolerance = 1e-7; // N
	double		mLoadRelativeTolerance = 1e-8, mFrameTolerance = 1e-8;
	double		mBoundaryTolerance = 16 * std::numeric_limits<double>::epsilon();
	double		mRankAbsoluteTolerance = 0, mRankRelativeTolerance = 0; // relative floor = dimension * epsilon
	double		mLinearAbsoluteTolerance = 1e-12, mLinearRelativeTolerance = 1e-7;
	double		mArmijo = 1e-4, mShrink = 0.5, mInitialDamping = 1e-6, mDampingGrowth = 10;
	double		mIncrementTolerance = 1e-14; // scaled increment
	std::size_t mMaxInnerIterations = 64, mMaxOuterIterations = 16, mMaxSvdSweeps = 80;
	std::size_t mMaxBacktracks = 24, mMaxBranchRetries = 8, mMaxDampingRetries = 10;
	bool		mRecordTrace = false;
};
enum class ContactSolveStatus
{
	Converged,
	InvalidInput,
	InnerIterationLimit,
	OuterIterationLimit,
	Stagnation,
	LineSearchFailed,
	NumericalFailure
};
enum class ContactStage
{
	Prepare,
	Evaluate,
	Linear,
	Search,
	Outer,
	Accept
};
enum class ContactDirection
{
	Newton,
	DampedLeastSquares,
	SmoothNewton,
	SmoothDamped
};
struct ContactLinearDiagnostics
{
	std::size_t mDimension = 0, mRank = 0;
	double		mThreshold = 0, mLargestSingular = 0, mSmallestRetained = 0, mResidual = 0, mRelativeResidual = 0;
};
struct ContactIteration
{
	std::size_t				 mOuter = 0, mInner = 0, mSampleCount = 0;
	ContactLinearDiagnostics mLinear;
	ContactDirection		 mDirection = ContactDirection::Newton;
	double					 mAlpha = 0, mDamping = 0, mMeritBefore = 0, mMeritAfter = 0, mPredictedDecrease = 0, mActualDecrease = 0;
};
enum class ContactAttemptStatus
{
	Accepted,
	LinearResidual,
	NonDescent,
	UnrepresentableTrial,
	InsufficientDecrease
};
struct ContactAttempt
{
	std::size_t			 mOuter, mInner;
	ContactDirection	 mDirection;
	double				 mDamping, mAlpha;
	ContactAttemptStatus mStatus;
};
struct ContactPointResult
{
	// Gap and material slip are in metres. Loads, disk quantities and lambda are in newtons.
	std::uint64_t		mFeatureId;
	double				mGap, mFrozenLoad, mNormalLoad, mRadius;
	std::array<Vec3, 2> mTangentsWorld;
	ContactPair			mSlip, mLambda;
	Vec3				mTangentForceWorld;
	double				mProjectionResidual, mDiskExcess;
	ContactState		mState;
	ContactBranch		mBranch;
	std::size_t			mBranchRetries = 0;
};
struct ContactBranchRetry
{
	std::uint64_t mFeatureId;
	ContactBranch mFrom, mTo;
	bool		  mLinearResidualFailed;
};
struct ContactSolveDiagnostics
{
	std::optional<ContactStage>		mFailureStage;
	std::string						mField;
	std::optional<std::uint64_t>	mFeatureId;
	std::size_t						mInnerIterations = 0, mOuterIterations = 0, mEvaluations = 0, mBacktracks = 0, mNonFiniteTrials = 0, mBranchRetries = 0, mDampingRetries = 0;
	double							mForceScale = 0, mLengthScale = 0, mAngleScale = 0;
	std::optional<double>			mInitialMerit, mFinalMerit;
	Vec3							mForceResidual, mTorqueResidual;
	double							mScaledForceResidual = 0, mScaledTorqueResidual = 0, mMaxScaledProjectionResidual = 0, mMaxLoadChange = 0;
	ContactIteration				mLastIteration;
	std::vector<ContactIteration>	mTrace;
	std::vector<ContactAttempt>		mAttempts;
	double							mLastAcceptedAlpha = 0;
	std::vector<ContactBranchRetry> mRetryTrace;
	std::vector<ContactPointResult> mPoints; // candidate values, accepted only with a solution
	std::vector<std::uint64_t>		mFormed, mRetained, mReleased;
};
struct ContactStepSolution
{
	Transform						 mPose;
	std::vector<ContactPointResult>	 mContacts;
	std::vector<ContactHistoryEntry> mHistory; // loaded features only
};
struct ContactSolveResult
{
	ContactSolveStatus				   mStatus = ContactSolveStatus::NumericalFailure;
	ContactSolveDiagnostics			   mDiagnostics;
	std::optional<ContactStepSolution> mSolution; // populated exactly on Converged
};
class ContactSolver
{
  public:
	// History belongs to the caller. Publish the pose and history together on convergence.
	virtual ~ContactSolver() = default;
	[[nodiscard]] virtual ContactSolveResult Solve(const ContactStepInput &, const ContactSolveOptions & = {}) const = 0;
};
[[nodiscard]] const CapabilitySlot<ContactSolver> &ContactSolverSlot();
[[nodiscard]] CapabilityRegistration			   SemismoothContactSolverPlugin();
} // namespace HibikiPhysics
