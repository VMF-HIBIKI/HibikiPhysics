#include "ContactSolverInternal.h"
#include <numeric>

namespace HibikiPhysics::ContactDetail
{
namespace
{
double RowScale(std::size_t i, const ContactSolveOptions &o)
{
	return i >= 3 && i < 6 ? 1 / (o.mForceScale * o.mLengthScale) : 1 / o.mForceScale;
}
double UnknownScale(std::size_t i, const ContactSolveOptions &o)
{
	if (i < 3)
		return o.mLengthScale;
	return i < 6 ? o.mAngleScale : o.mForceScale;
}
double ScaledNorm(const System &system, const ContactSolveOptions &o)
{
	double norm = 0;
	for (std::size_t i = 0; i < system.mResidual.size(); ++i)
		norm = std::hypot(norm, system.mResidual[i] * RowScale(i, o));
	return norm;
}
std::optional<Candidate> Trial(const Candidate &base, const Vector &step, double alpha)
{
	const Vec3	 offset{alpha * step[0], alpha * step[1], alpha * step[2]};
	const Vec3	 angle{alpha * step[3], alpha * step[4], alpha * step[5]};
	const double radians = angle.Length();
	const auto	 pos = base.mPose.GetPosition() + offset;
	if (!Finite(pos) || !std::isfinite(radians))
		return {};
	Candidate  candidate = base;
	const auto dq = radians > 0 ? Quat::FromAxisAngle(angle, radians) : Quat{};
	candidate.mPose = Transform(pos, dq * base.mPose.GetRotation());
	for (std::size_t i = 6; i < step.size(); ++i)
		candidate.mLambda[(i - 6) / 2][i % 2] += alpha * step[i];
	return candidate;
}
struct Search
{
	const ContactStepInput		   &input;
	const ContactSolveOptions	   &options;
	const std::vector<FrozenPoint> &points;
	const System				   &system;
	const Matrix				   &matrix;
	const Vector				   &rhs;
	ContactSolveDiagnostics		   &diagnostics;
	bool							smooth;
	void							Trace(const ContactIteration &record, double alpha, ContactAttemptStatus status) const
	{
		if (options.mRecordTrace)
			diagnostics.mAttempts.push_back({record.mOuter, record.mInner, record.mDirection, record.mDamping, alpha, status});
	}
	bool Run(const Vector &scaled, ContactIteration &record, Candidate &candidate) const
	{
		if (!Finite(scaled))
		{
			Trace(record, 0, ContactAttemptStatus::UnrepresentableTrial);
			return false;
		}
		Vector step = scaled;
		for (std::size_t i = 0; i < step.size(); ++i)
			step[i] *= UnknownScale(i, options);
		const double slope = std::inner_product(step.begin(), step.end(), system.mResidual.begin(), 0.0);
		const double norm = Norm(rhs);
		const double before = smooth ? system.mEnergy : 0.5 * norm * norm;
		if (smooth && !(slope < 0))
		{
			Trace(record, 0, ContactAttemptStatus::NonDescent);
			return false;
		}
		double alpha = 1;
		for (std::size_t backtrack = 0;; ++backtrack)
		{
			const auto trial = Trial(candidate, step, alpha);
			++diagnostics.mEvaluations;
			const auto value = trial ? Assemble(input, options, points, *trial) : std::nullopt;
			if (value)
			{
				const double afterNorm = ScaledNorm(*value, options);
				const double after = smooth ? value->mEnergy : 0.5 * afterNorm * afterNorm;
				const double model = LinearResidual(matrix, scaled, rhs, alpha);
				const double pred = smooth ? -alpha * slope : 0.5 * (norm - model) * (norm + model);
				const double required = options.mArmijo * ((smooth || record.mDamping > 0) ? pred : alpha * norm * norm);
				record.mMeritBefore = before;
				record.mMeritAfter = after;
				record.mActualDecrease = before - after;
				record.mPredictedDecrease = pred;
				if (std::isfinite(after) && std::isfinite(pred) && pred > 0 && record.mActualDecrease >= required)
				{
					Trace(record, alpha, ContactAttemptStatus::Accepted);
					record.mAlpha = alpha;
					candidate = *trial;
					return true;
				}
				Trace(record, alpha, ContactAttemptStatus::InsufficientDecrease);
			}
			else
			{
				++diagnostics.mNonFiniteTrials;
				Trace(record, alpha, ContactAttemptStatus::UnrepresentableTrial);
			}
			if (backtrack == options.mMaxBacktracks)
				break;
			++diagnostics.mBacktracks;
			alpha *= options.mShrink;
		}
		return false;
	}
};
} // namespace
bool Inspect(const System &system, const ContactSolveOptions &o, ContactSolveDiagnostics &d)
{
	const auto &f = system.mResidual;
	d.mForceResidual = {f[0], f[1], f[2]};
	d.mTorqueResidual = {f[3], f[4], f[5]};
	d.mScaledForceResidual = d.mForceResidual.Length() * RowScale(0, o);
	d.mScaledTorqueResidual = d.mTorqueResidual.Length() * RowScale(3, o);
	d.mMaxScaledProjectionResidual = 0;
	d.mPoints = system.mPoints;
	bool feasible = true;
	for (const auto &p : d.mPoints)
	{
		d.mMaxScaledProjectionResidual = std::max(d.mMaxScaledProjectionResidual, p.mProjectionResidual / o.mForceScale);
		feasible = feasible && p.mState != ContactState::Undetermined;
	}
	const double norm = ScaledNorm(system, o);
	d.mFinalMerit = 0.5 * norm * norm;
	if (!d.mInitialMerit)
		d.mInitialMerit = d.mFinalMerit;
	return feasible && std::max({d.mScaledForceResidual, d.mScaledTorqueResidual, d.mMaxScaledProjectionResidual}) <= o.mResidualTolerance;
}
ContactSolveStatus SolveInner(const ContactStepInput &input, const ContactSolveOptions &o, std::vector<FrozenPoint> &points, Candidate &candidate, ContactSolveDiagnostics &d)
{
	const bool smooth = std::ranges::all_of(points, [](const auto &p)
											{ return p.mSample.mFrictionCoefficient == 0; });
	bool	   lastSmall = false;
	for (std::size_t inner = 0;; ++inner)
	{
		++d.mEvaluations;
		auto system = Assemble(input, o, points, candidate);
		d.mFailureStage = ContactStage::Evaluate;
		if (!system)
			return ContactSolveStatus::NumericalFailure;
		if (Inspect(*system, o, d))
			return ContactSolveStatus::Converged;
		if (!std::isfinite(*d.mFinalMerit))
			return ContactSolveStatus::NumericalFailure;
		if (inner >= o.mMaxInnerIterations)
			return ContactSolveStatus::InnerIterationLimit;
		const std::size_t n = smooth ? 6 : system->mResidual.size();
		Vector			  rhs(n);
		for (std::size_t i = 0; i < n; ++i)
			rhs[i] = -system->mResidual[i] * RowScale(i, o);
		const double			 rhsNorm = Norm(rhs);
		std::vector<std::size_t> ties;
		for (std::size_t k = 0; k < points.size(); ++k)
		{
			points[k].mBranch = system->mPoints[k].mBranch;
			if (Boundary(points[k].mBranch))
				ties.push_back(k);
		}
		std::vector<ContactBranch> endpoints;
		for (const auto k : ties)
			endpoints.push_back(points[k].mBranch);
		const auto		 retries = std::min(o.mMaxBranchRetries, ties.size() + (ties.size() > 1 ? 1 : 0));
		bool			 accepted = false, linearFailed = false;
		double			 increment = 0;
		ContactIteration record;
		record.mInner = inner;
		record.mOuter = d.mOuterIterations;
		record.mSampleCount = points.size();
		for (std::size_t attempt = 0; attempt <= retries && !accepted; ++attempt)
		{
			if (attempt > 0)
			{
				++d.mBranchRetries;
				for (std::size_t j = 0; j < ties.size(); ++j)
				{
					points[ties[j]].mBranch = endpoints[j];
					if (attempt <= ties.size() && j + 1 != attempt)
						continue;
					auto	  &point = points[ties[j]];
					const auto from = point.mBranch;
					point.mBranch = Exterior(from) ? ContactBranch::BoundaryInterior : ContactBranch::BoundaryExterior;
					++point.mRetries;
					if (o.mRecordTrace)
						d.mRetryTrace.push_back({point.mSample.mFeatureId, from, point.mBranch, linearFailed});
				}
				++d.mEvaluations;
				d.mFailureStage = ContactStage::Evaluate;
				system = Assemble(input, o, points, candidate);
				if (!system)
					return ContactSolveStatus::NumericalFailure;
			}
			Matrix matrix(n);
			for (std::size_t i = 0; i < n; ++i)
				for (std::size_t j = 0; j < n; ++j)
					matrix(i, j) = RowScale(i, o) * system->mJacobian(i, j) * UnknownScale(j, o);
			d.mFailureStage = ContactStage::Linear;
			record.mLinear.mDimension = n;
			d.mLastIteration = record;
			const auto factors = Factor(matrix, o);
			if (!factors)
				return ContactSolveStatus::NumericalFailure;
			const Search search{input, o, points, *system, matrix, rhs, d, smooth};
			const auto	 budget = attempt == retries ? o.mMaxDampingRetries : 0;
			double		 damping = 0;
			for (std::size_t retry = 0; retry <= budget && !accepted; ++retry)
			{
				d.mFailureStage = ContactStage::Linear;
				record.mLinear = factors->mInfo;
				record.mDamping = damping;
				record.mDirection = smooth ? (retry ? ContactDirection::SmoothDamped : ContactDirection::SmoothNewton) : (retry ? ContactDirection::DampedLeastSquares : ContactDirection::Newton);
				Vector direction;
				if (smooth && retry)
				{
					auto shifted = matrix;
					for (std::size_t i = 0; i < n; ++i)
						shifted(i, i) += damping;
					const auto shiftedFactors = Factor(shifted, o);
					if (!shiftedFactors)
						return ContactSolveStatus::NumericalFailure;
					direction = Direction(*shiftedFactors, rhs, 0);
				}
				else
					direction = Direction(*factors, rhs, damping);
				record.mLinear.mResidual = LinearResidual(matrix, direction, rhs, 1);
				record.mLinear.mRelativeResidual = rhsNorm > 0 ? record.mLinear.mResidual / rhsNorm : record.mLinear.mResidual;
				linearFailed = !(std::isfinite(record.mLinear.mResidual) && record.mLinear.mResidual <= o.mLinearAbsoluteTolerance + o.mLinearRelativeTolerance * rhsNorm);
				if (retry || !linearFailed)
				{
					d.mFailureStage = ContactStage::Search;
					accepted = search.Run(direction, record, candidate);
					increment = record.mAlpha * Norm(direction);
				}
				else
					search.Trace(record, 0, ContactAttemptStatus::LinearResidual);
				d.mLastIteration = record;
				if (!accepted && retry < budget)
				{
					d.mFailureStage = ContactStage::Linear;
					++d.mDampingRetries;
					damping = retry ? damping * o.mDampingGrowth : o.mInitialDamping;
					if (!std::isfinite(damping))
						return ContactSolveStatus::NumericalFailure;
				}
			}
		}
		if (!accepted)
		{
			for (std::size_t i = 0; i < points.size(); ++i)
			{
				d.mPoints[i].mBranch = points[i].mBranch;
				d.mPoints[i].mBranchRetries = points[i].mRetries;
			}
			if (d.mFailureStage == ContactStage::Linear)
				return ContactSolveStatus::NumericalFailure;
			return lastSmall ? ContactSolveStatus::Stagnation : ContactSolveStatus::LineSearchFailed;
		}
		++d.mInnerIterations;
		d.mLastAcceptedAlpha = record.mAlpha;
		if (o.mRecordTrace)
			d.mTrace.push_back(record);
		// The accepted trial, including its selected boundary endpoint, seeds the next evaluation.
		if (increment <= o.mIncrementTolerance && lastSmall)
		{
			d.mFailureStage = ContactStage::Evaluate;
			++d.mEvaluations;
			const auto end = Assemble(input, o, points, candidate);
			if (!end)
				return ContactSolveStatus::NumericalFailure;
			if (!Inspect(*end, o, d))
				return ContactSolveStatus::Stagnation;
		}
		lastSmall = increment <= o.mIncrementTolerance;
	}
}
} // namespace HibikiPhysics::ContactDetail
