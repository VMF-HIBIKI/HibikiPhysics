#include "ContactSolverInternal.h"
#include <map>

namespace HibikiPhysics
{
namespace
{
using namespace ContactDetail;
using History = std::map<std::uint64_t, ContactHistoryEntry>;

bool FrameValid(Vec3 normal, const std::array<Vec3, 2> &t, double tol)
{
	const auto unit = [tol](Vec3 axis)
	{ return std::abs(axis.Length() - 1) <= tol; };
	const bool orthogonal = std::abs(t[0].Dot(t[1])) <= tol && std::abs(t[0].Dot(normal)) <= tol && std::abs(t[1].Dot(normal)) <= tol;
	return unit(normal) && unit(t[0]) && unit(t[1]) && orthogonal && (t[0].Cross(t[1]) - normal).Length() <= tol;
}
const char *InvalidOptions(const ContactSolveOptions &o)
{
	for (double x : {o.mForceScale, o.mLengthScale, o.mAngleScale, o.mInitialDamping})
		if (!(x > 0 && std::isfinite(x)))
			return "scales or initial damping";
	const double torqueScale = o.mForceScale * o.mLengthScale;
	if (!std::isfinite(1 / o.mForceScale) || !std::isfinite(torqueScale) || !std::isfinite(1 / torqueScale))
		return "torque/force row scale";
	for (double x : {o.mResidualTolerance, o.mSlipTolerance, o.mForceTolerance, o.mLoadAbsoluteTolerance, o.mLoadRelativeTolerance, o.mRankAbsoluteTolerance, o.mRankRelativeTolerance, o.mLinearAbsoluteTolerance, o.mLinearRelativeTolerance, o.mFrameTolerance, o.mAnchorTolerance, o.mBoundaryTolerance, o.mIncrementTolerance})
		if (x < 0 || !std::isfinite(x))
			return "tolerance";
	if (!(o.mArmijo > 0 && o.mArmijo < 0.5 && o.mShrink > 0 && o.mShrink < 1 && o.mDampingGrowth > 1 && std::isfinite(o.mDampingGrowth)))
		return "line search";
	if (o.mFrameTolerance >= 1 || o.mBoundaryTolerance >= 1)
		return "frame or boundary tolerance";
	if (o.mMaxSvdSweeps == 0)
		return "SVD sweeps";
	// Leave room for inclusive loop bounds and their increments.
	for (auto budget : {o.mMaxInnerIterations, o.mMaxOuterIterations, o.mMaxSvdSweeps, o.mMaxBacktracks, o.mMaxBranchRetries, o.mMaxDampingRetries})
		if (budget == std::numeric_limits<std::size_t>::max())
			return "iteration budget";
	return nullptr;
}
std::optional<std::vector<FrozenPoint>> Freeze(const ContactStepInput &input, const ContactSolveOptions &o, const Transform &pose, ContactSolveResult &result)
{
	auto	   refreshed = input.mRefreshSamples ? input.mRefreshSamples(pose) : std::vector<ContactSample>{};
	const auto samples = input.mRefreshSamples ? std::span<const ContactSample>(refreshed) : input.mSamples;
	auto	  &d = result.mDiagnostics;
	if (!ValidDimension(samples.size()))
	{
		d.mField = "system dimension";
		result.mStatus = ContactSolveStatus::NumericalFailure;
		return {};
	}
	std::vector<FrozenPoint> points;
	points.reserve(samples.size());
	for (const auto &s : samples)
	{
		const char *field = nullptr;
		if (!std::isfinite(s.mStartGap))
			field = "start gap";
		else if (!std::isfinite(s.mStiffness) || s.mStiffness < 0)
			field = "stiffness";
		else if (!std::isfinite(s.mFrictionCoefficient) || s.mFrictionCoefficient < 0)
			field = "friction coefficient";
		else if (!std::isfinite(s.mRho) || s.mRho <= 0)
			field = "rho";
		else if (!FrameValid(s.mNormalWorld, s.mTangentsWorld, o.mFrameTolerance))
			field = "contact frame";
		else if (!Finite(s.mLocalAnchor) || !Finite(s.mStartPointWorld) || !((input.mStartPose.TransformPoint(s.mLocalAnchor) - s.mStartPointWorld).Length() <= o.mAnchorTolerance))
			field = "start anchor";
		if (field)
		{
			result.mStatus = ContactSolveStatus::InvalidInput;
			d.mField = field;
			d.mFeatureId = s.mFeatureId;
			return {};
		}
		const auto geometry = EvaluatePoint(input.mStartPose, pose, s);
		if (!std::isfinite(geometry.mGap) || !std::isfinite(geometry.mLoad * s.mFrictionCoefficient))
		{
			d.mFeatureId = s.mFeatureId;
			d.mField = "normal load";
			result.mStatus = ContactSolveStatus::NumericalFailure;
			return {};
		}
		points.push_back({s, geometry.mLoad, ContactBranch::Interior});
	}
	std::ranges::sort(points, {}, [](const auto &p)
					  { return p.mSample.mFeatureId; });
	for (std::size_t i = 1; i < points.size(); ++i)
		if (points[i].mSample.mFeatureId == points[i - 1].mSample.mFeatureId)
		{
			result.mStatus = ContactSolveStatus::InvalidInput;
			d.mField = "duplicate feature ID";
			d.mFeatureId = points[i].mSample.mFeatureId;
			return {};
		}
	return points;
}
ContactHistoryEntry Entry(const FrozenPoint &p, ContactPair lambda)
{
	const auto &s = p.mSample;
	return {s.mFeatureId, s.mLocalAnchor, s.mNormalWorld, s.mTangentsWorld, p.mLoad, lambda, p.mBranch};
}
template <class Previous>
bool Continuous(const Previous &old, const ContactSample &sample, const ContactSolveOptions &o)
{
	return (old.mLocalAnchor - sample.mLocalAnchor).Length() <= o.mAnchorTolerance && (old.mNormalWorld - sample.mNormalWorld).Length() <= o.mFrameTolerance;
}
void Transport(const History &history, std::vector<FrozenPoint> &points, Candidate &candidate, const ContactSolveOptions &o)
{
	candidate.mLambda.assign(points.size(), {});
	for (std::size_t i = 0; i < points.size(); ++i)
	{
		auto	   &p = points[i];
		const auto &s = p.mSample;
		const auto	found = history.find(s.mFeatureId);
		if (found == history.end() || found->second.mNormalLoad == 0 || !Continuous(found->second, s, o))
			continue;
		const auto &old = found->second;
		const auto	world = old.mTangentsWorld[0] * old.mLambda[0] + old.mTangentsWorld[1] * old.mLambda[1];
		candidate.mLambda[i] = {s.mTangentsWorld[0].Dot(world), s.mTangentsWorld[1].Dot(world)};
		p.mBranch = old.mBranch;
	}
}
void ClipSeeds(const std::vector<FrozenPoint> &points, Candidate &candidate)
{
	for (std::size_t i = 0; i < points.size(); ++i)
		candidate.mLambda[i] = Project(candidate.mLambda[i], points[i].mLoad * points[i].mSample.mFrictionCoefficient, 0, false).mValue;
}
bool Stable(const std::vector<FrozenPoint> &previous, std::vector<FrozenPoint> &next, const ContactSolveOptions &o, ContactSolveDiagnostics &d)
{
	bool stable = previous.size() == next.size();
	d.mMaxLoadChange = 0;
	for (auto &p : next)
	{
		const auto &s = p.mSample;
		const auto	it = std::ranges::lower_bound(previous, s.mFeatureId, {}, [](const auto &v)
												  { return v.mSample.mFeatureId; });
		if (it == previous.end() || it->mSample.mFeatureId != s.mFeatureId)
		{
			stable = false;
			continue;
		}
		p.mRetries = it->mRetries;
		const double diff = std::abs(it->mLoad - p.mLoad);
		d.mMaxLoadChange = std::max(d.mMaxLoadChange, diff);
		const auto &old = it->mSample;
		const bool	samePlane = Continuous(old, s, o) && std::abs(old.mStartGap - s.mStartGap) <= o.mAnchorTolerance;
		const bool	sameLoad = (it->mLoad > 0) == (p.mLoad > 0) && diff <= o.mLoadAbsoluteTolerance + o.mLoadRelativeTolerance * std::max(it->mLoad, p.mLoad);
		const bool	sameMaterial = old.mStiffness == s.mStiffness && old.mFrictionCoefficient == s.mFrictionCoefficient && old.mRho == s.mRho;
		stable = stable && samePlane && sameLoad && sameMaterial;
	}
	return stable;
}

class SemismoothSolver final : public ContactSolver
{
  public:
	ContactSolveResult Solve(const ContactStepInput &input, const ContactSolveOptions &o) const override
	{
		ContactSolveResult result;
		auto			  &d = result.mDiagnostics;
		d.mForceScale = o.mForceScale;
		d.mLengthScale = o.mLengthScale;
		d.mAngleScale = o.mAngleScale;
		d.mFailureStage = ContactStage::Prepare;
		result.mStatus = ContactSolveStatus::InvalidInput;
		if (const auto field = InvalidOptions(o))
		{
			d.mField = field;
			return result;
		}
		if (!input.mSmoothPotential)
		{
			d.mField = "smooth potential";
			return result;
		}
		History initial;
		for (const auto &entry : input.mHistory)
		{
			if (!Finite(entry.mLambda) || !Finite(entry.mLocalAnchor) || !FrameValid(entry.mNormalWorld, entry.mTangentsWorld, o.mFrameTolerance) || !std::isfinite(entry.mNormalLoad) || entry.mNormalLoad < 0 || !initial.emplace(entry.mFeatureId, entry).second)
			{
				d.mField = "contact history";
				d.mFeatureId = entry.mFeatureId;
				return result;
			}
		}
		Candidate candidate{input.mInitialPose, {}};
		auto	  points = Freeze(input, o, candidate.mPose, result);
		if (!points)
			return result;
		Transport(initial, *points, candidate, o);
		ClipSeeds(*points, candidate);
		for (std::size_t outer = 0; outer < o.mMaxOuterIterations; ++outer)
		{
			++d.mOuterIterations;
			result.mStatus = SolveInner(input, o, *points, candidate, d);
			if (result.mStatus != ContactSolveStatus::Converged)
				return result;
			History temporary;
			for (std::size_t i = 0; i < points->size(); ++i)
			{
				auto &p = (*points)[i];
				p.mBranch = d.mPoints[i].mBranch;
				temporary.emplace(p.mSample.mFeatureId, Entry(p, candidate.mLambda[i]));
			}
			d.mFailureStage = ContactStage::Outer;
			auto next = Freeze(input, o, candidate.mPose, result);
			if (!next)
				return result;
			const bool stable = Stable(*points, *next, o, d);
			Transport(temporary, *next, candidate, o);
			++d.mEvaluations;
			d.mFailureStage = ContactStage::Accept;
			const auto actual = Assemble(input, o, *next, candidate);
			if (!actual)
			{
				result.mStatus = ContactSolveStatus::NumericalFailure;
				return result;
			}
			if (Inspect(*actual, o, d) && stable)
			{
				std::vector<ContactHistoryEntry> committed;
				for (std::size_t i = 0; i < next->size(); ++i)
				{
					auto	  &p = (*next)[i];
					auto	  &point = d.mPoints[i];
					const auto id = p.mSample.mFeatureId;
					point.mFrozenLoad = (*points)[i].mLoad;
					p.mBranch = point.mBranch;
					const auto old = initial.find(id);
					const bool retained = old != initial.end() && old->second.mNormalLoad > 0 && Continuous(old->second, p.mSample, o);
					if (p.mLoad > 0)
					{
						(retained ? d.mRetained : d.mFormed).push_back(id);
						committed.push_back(Entry(p, candidate.mLambda[i]));
					}
					else if (retained)
						point.mState = ContactState::Released;
				}
				for (const auto &[id, old] : initial)
					if (old.mNormalLoad > 0 && !std::ranges::binary_search(d.mRetained, id))
						d.mReleased.push_back(id);
				result.mSolution.emplace(ContactStepSolution{candidate.mPose, d.mPoints, std::move(committed)});
				d.mFailureStage.reset();
				return result;
			}
			points = std::move(next);
			ClipSeeds(*points, candidate);
		}
		d.mFailureStage = ContactStage::Outer;
		result.mStatus = ContactSolveStatus::OuterIterationLimit;
		return result;
	}
};
} // namespace
const CapabilitySlot<ContactSolver> &ContactSolverSlot()
{
	static const CapabilitySlot<ContactSolver> slot("contact.solver");
	return slot;
}
CapabilityRegistration SemismoothContactSolverPlugin()
{
	return ContactSolverSlot().Factory("hibiki.contact.semismooth", []
									   { return std::make_unique<SemismoothSolver>(); });
}
} // namespace HibikiPhysics
