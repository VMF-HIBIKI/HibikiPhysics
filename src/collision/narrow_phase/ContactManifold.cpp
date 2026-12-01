#include "NarrowPhaseInternal.h"

#include <bit>
#include <numeric>

namespace HibikiPhysics::NarrowPhaseDetail
{
namespace
{
double SumTranslation(std::array<double, 4> inTerms, double inFallback, double &outRoundoff)
{
	std::array<double, 4> partials{};
	std::size_t			  count = 0;
	for (double term : inTerms)
	{
		std::size_t retained = 0;
		for (std::size_t i = 0; i < count; ++i)
		{
			double part = partials[i];
			if (std::abs(part) > std::abs(term))
				std::swap(term, part);
			const double high = term + part;
			if (!std::isfinite(high))
			{
				const double a = inTerms[0] + inTerms[1], minusB = inTerms[2] + inTerms[3];
				const double delta = Checked(inFallback);
				outRoundoff = std::abs(SumResidual(inTerms[0], inTerms[1], a)) +
							  std::abs(SumResidual(inTerms[2], inTerms[3], minusB)) + std::abs(SumResidual(a, minusB, delta));
				return delta;
			}
			// FastTwoSum retains the rounded-off limb before a later term can cancel high.
			const double low = part - (high - term);
			if (low != 0)
				partials[retained++] = low;
			term = high;
		}
		partials[retained] = term;
		count = retained + 1;
	}
	double sum = partials[0];
	outRoundoff = 0;
	for (std::size_t i = 1; i < count; ++i)
	{
		const double next = Checked(sum + partials[i]);
		outRoundoff += std::abs(SumResidual(sum, partials[i], next));
		sum = next;
	}
	return sum;
}

Vec3 CentreDelta(const NarrowPhaseQuery &inQuery, const Transform &inWorldA, const Transform &inWorldB, Vec3 &outRoundoff)
{
	const auto &a = inQuery.mA;
	const auto &b = inQuery.mB;
	const Vec3	originA = a.mWorldFromBody.GetPosition(), originB = b.mWorldFromBody.GetPosition();
	const Vec3	offsetA = a.mWorldFromBody.TransformDirection(a.mBodyFromShape.GetPosition());
	const Vec3	offsetB = b.mWorldFromBody.TransformDirection(b.mBodyFromShape.GetPosition());
	const Vec3	fallback = inWorldA.GetPosition() - inWorldB.GetPosition();
	const auto	sum = [&](std::size_t inAxis, double &outError)
	{
		return SumTranslation({Component(originA, inAxis), Component(offsetA, inAxis),
							   -Component(originB, inAxis), -Component(offsetB, inAxis)},
							  Component(fallback, inAxis), outError);
	};
	return {sum(0, outRoundoff.mX), sum(1, outRoundoff.mY), sum(2, outRoundoff.mZ)};
}
} // namespace

ShapePair::ShapePair(const NarrowPhaseQuery &inQuery)
	: mQuery(inQuery),
	  mWorldA(inQuery.mA.mWorldFromBody * inQuery.mA.mBodyFromShape),
	  mWorldB(inQuery.mB.mWorldFromBody * inQuery.mB.mBodyFromShape),
	  mFeaturePrefix((FeatureId{1} << 32) | (static_cast<FeatureId>(KindOf(inQuery.mA.mShape)) << 24) |
					 (static_cast<FeatureId>(KindOf(inQuery.mB.mShape)) << 16))
{
	mDelta = CentreDelta(inQuery, mWorldA, mWorldB, mDeltaRoundoff);
}

Transform ShapePair::AInB() const
{
	const Quat inverse = mWorldB.GetRotation().Inverse();
	return {Checked(inverse.Rotate(mDelta)), inverse * mWorldA.GetRotation()};
}

Transform ShapePair::BInA() const
{
	const Quat inverse = mWorldA.GetRotation().Inverse();
	return {Checked(inverse.Rotate(-mDelta)), inverse * mWorldB.GetRotation()};
}

BoxMask BoundaryMask(Vec3 inPoint, const HalfExtents &inHalf, double inRelativeError)
{
	BoxMask mask = 0;
	for (std::size_t axis = 0; axis < 3; ++axis)
	{
		const double coordinate = Component(inPoint, axis);
		const double error = std::min(inRelativeError, 0.25) * inHalf[axis];
		if (std::abs(std::abs(coordinate) - inHalf[axis]) <= error)
			mask |= FaceMask(axis, coordinate > 0);
	}
	return mask;
}

unsigned BoxFeature(BoxMask inMask)
{
	const unsigned dimension = 3u - static_cast<unsigned>(std::popcount(inMask));
	if (dimension == 2)
		return 1u + static_cast<unsigned>(std::countr_zero(inMask));

	unsigned signs = 0, nextBit = 0, freeAxis = 0;
	for (unsigned axis = 0; axis < 3; ++axis)
	{
		if ((inMask & (3u << (axis * 2))) == 0)
			freeAxis = axis;
		else
		{
			if ((inMask & FaceMask(axis, true)) != 0)
				signs |= 1u << nextBit;
			++nextBit;
		}
	}
	if (dimension == 0)
		return 19u + signs;
	if (dimension == 1)
		return 7u + 4u * freeAxis + signs;
	// Zero marks an interior point during distance enumeration.
	return 0;
}

void Candidates::Add(Candidate inCandidate, double inMargin)
{
	if (Checked(inCandidate.mGap) > inMargin)
		return;
	if (mCount == mValues.size())
		throw std::logic_error("Narrow phase exceeded candidate capacity");
	mValues[mCount++] = inCandidate;
}

Candidate MakeCandidate(const ShapePair &inPair, Vec3 inLocalA, Vec3 inLocalB, double inGap,
						unsigned inFeatureA, unsigned inFeatureB, std::array<double, 2> inProjection)
{
	return {Checked(inLocalA), Checked(inLocalB), Checked(inGap),
			inPair.mFeaturePrefix | (static_cast<FeatureId>(inFeatureA) << 8) | inFeatureB, inProjection};
}

namespace
{
using Point2 = std::array<double, 2>;
using Index = std::size_t;
using ProjectionScale = std::array<int, 2>;

ProjectionScale ProjectionExponents(std::span<const Candidate> inPoints)
{
	Point2 low = inPoints.front().mProjection, high = low;
	for (const Candidate &point : inPoints)
		for (Index axis = 0; axis < 2; ++axis)
		{
			low[axis] = std::min(low[axis], point.mProjection[axis]);
			high[axis] = std::max(high[axis], point.mProjection[axis]);
		}
	ProjectionScale exponents{};
	for (Index axis = 0; axis < 2; ++axis)
	{
		const double origin = std::midpoint(low[axis], high[axis]);
		const double span = std::max(high[axis] - origin, origin - low[axis]);
		if (span > 0)
			exponents[axis] = std::ilogb(span);
	}
	return exponents;
}

Point2 Difference(Point2 inA, Point2 inB, ProjectionScale inScale)
{
	Point2 edge{};
	for (Index axis = 0; axis < 2; ++axis)
	{
		const double delta = inA[axis] - inB[axis];
		const int	 exponent = -inScale[axis];
		// Subtract first to preserve the resolution of a short edge far from the origin.
		edge[axis] = std::isfinite(delta) ? std::scalbn(delta, exponent) : std::scalbn(inA[axis], exponent) - std::scalbn(inB[axis], exponent);
	}
	return edge;
}

struct Determinant
{
	double mValue, mError;
};

Determinant Turn(Point2 inA, Point2 inB, Point2 inC, ProjectionScale inScale)
{
	const std::array edges{Difference(inB, inA, inScale), Difference(inC, inB, inScale), Difference(inA, inC, inScale)};
	const auto		 lengthSquared = [](Point2 inEdge)
	{ return inEdge[0] * inEdge[0] + inEdge[1] * inEdge[1]; };
	Index longest = 0;
	for (Index i = 1; i < edges.size(); ++i)
		if (lengthSquared(edges[i]) > lengthSquared(edges[longest]))
			longest = i;

	// Any successive pair gives the same orientation. Use the shorter edges
	// so a long, thin triangle does not subtract two products of squared length.
	const Point2 a = edges[(longest + 1) % 3], b = edges[(longest + 2) % 3];
	const double positive = a[0] * b[1], negative = a[1] * b[0];
	return {positive - negative, cRoundoff * (std::abs(positive) + std::abs(negative))};
}

struct Hull
{
	std::array<Index, 8>	 mIndices{};
	Index					 mCount{};
	double					 mArea{};
	double					 mAreaError{};
	double					 mDeepest{};
	std::array<FeatureId, 4> mFeatures{};
};

Hull MakeHull(std::span<const Candidate> inPoints, std::span<const Index> inSorted, ProjectionScale inScale)
{
	Hull	   hull;
	const auto turn = [&](Index inA, Index inB, Index inC)
	{
		return Turn(inPoints[inA].mProjection, inPoints[inB].mProjection, inPoints[inC].mProjection, inScale);
	};
	const auto isNonLeftTurn = [&](Index inNext)
	{
		const Determinant det = turn(hull.mIndices[hull.mCount - 2], hull.mIndices[hull.mCount - 1], inNext);
		return det.mValue <= det.mError;
	};
	for (Index i : inSorted)
	{
		while (hull.mCount >= 2 && isNonLeftTurn(i))
			--hull.mCount;
		hull.mIndices[hull.mCount++] = i;
	}
	const Index lower = hull.mCount;
	for (Index i = inSorted.size() - 1; i > 0; --i)
	{
		const Index next = inSorted[i - 1];
		while (hull.mCount > lower && isNonLeftTurn(next))
			--hull.mCount;
		hull.mIndices[hull.mCount++] = next;
	}
	if (inSorted.size() > 1)
		--hull.mCount;
	for (Index i = 2; i < hull.mCount; ++i)
	{
		const Determinant det = turn(hull.mIndices[0], hull.mIndices[i - 1], hull.mIndices[i]);
		hull.mArea += det.mValue;
		hull.mAreaError += det.mError;
	}

	hull.mDeepest = std::numeric_limits<double>::infinity();
	for (Index i = 0; i < hull.mCount; ++i)
	{
		const Candidate &point = inPoints[hull.mIndices[i]];
		hull.mFeatures[i] = point.mFeature;
		hull.mDeepest = std::min(hull.mDeepest, point.mGap);
	}
	std::sort(hull.mFeatures.begin(), hull.mFeatures.begin() + hull.mCount);
	return hull;
}

bool Deeper(const Candidate &inA, const Candidate &inB)
{
	if (inA.mGap != inB.mGap)
		return inA.mGap < inB.mGap;
	return inA.mFeature < inB.mFeature;
}

Hull Reduce(std::span<const Candidate> inPoints)
{
	const ProjectionScale scale = ProjectionExponents(inPoints);
	std::array<Index, 8>  sorted{};
	for (Index i = 0; i < inPoints.size(); ++i)
		sorted[i] = i;
	std::sort(sorted.begin(), sorted.begin() + inPoints.size(), [&](Index inA, Index inB)
			  { return inPoints[inA].mProjection < inPoints[inB].mProjection; });

	if (inPoints.size() <= 4)
		return MakeHull(inPoints, {sorted.data(), inPoints.size()}, scale);

	std::array<Hull, 70> hulls{}; // At most C(8, 4) subsets.
	Index				 count = 0;
	for (Index i = 0; i + 3 < inPoints.size(); ++i)
		for (Index j = i + 1; j + 2 < inPoints.size(); ++j)
			for (Index k = j + 1; k + 1 < inPoints.size(); ++k)
				for (Index l = k + 1; l < inPoints.size(); ++l)
				{
					hulls[count++] = MakeHull(inPoints, std::array{sorted[i], sorted[j], sorted[k], sorted[l]}, scale);
				}

	const auto	options = std::span(hulls.data(), count);
	const Hull &maxArea = *std::ranges::max_element(options, {}, &Hull::mArea);
	if (maxArea.mArea == 0)
	{
		// With no distinguishable area, keep the farthest endpoints of the entire set.
		Hull   line;
		double length = -1;
		for (Index i = 0; i < inPoints.size(); ++i)
			for (Index j = i + 1; j < inPoints.size(); ++j)
			{
				const Point2 edge = Difference(inPoints[sorted[j]].mProjection, inPoints[sorted[i]].mProjection, scale);
				const double distance = std::hypot(edge[0], edge[1]);
				if (distance > length)
				{
					length = distance;
					line = MakeHull(inPoints, std::array{sorted[i], sorted[j]}, scale);
				}
			}
		return line;
	}
	const auto maxAreaOption = [&](const Hull &inHull)
	{
		return maxArea.mArea - inHull.mArea <= (maxArea.mAreaError + inHull.mAreaError) + cRoundoff * maxArea.mArea;
	};
	std::size_t corners = 0;
	for (const Hull &hull : options)
		if (maxAreaOption(hull))
			corners = std::max(corners, hull.mCount);

	double deepest = std::numeric_limits<double>::infinity();
	for (const Hull &hull : options)
		if (maxAreaOption(hull) && hull.mCount == corners)
			deepest = std::min(deepest, hull.mDeepest);

	double lengthScale = 0;
	for (const Candidate &point : inPoints)
		lengthScale = std::max({lengthScale, MaxAbs(point.mLocalA), MaxAbs(point.mLocalB), std::abs(point.mGap)});
	Hull best;
	for (const Hull &hull : options)
	{
		if (maxAreaOption(hull) && hull.mCount == corners && hull.mDeepest - deepest <= cRoundoff * lengthScale &&
			(best.mCount == 0 || hull.mFeatures < best.mFeatures))
			best = hull;
	}
	return best;
}

std::size_t CopyUniqueCandidates(std::span<const Candidate> inCandidates, std::array<Candidate, 8> &outPoints)
{
	std::size_t count = 0;
	for (const Candidate &candidate : inCandidates)
	{
		auto points = std::span(outPoints.data(), count);
		// Distinct topological corners may only be a few ULPs apart in the projection.
		const auto existing = std::find_if(points.begin(), points.end(), [&](const Candidate &inPoint)
										   { return inPoint.mFeature == candidate.mFeature || inPoint.mProjection == candidate.mProjection; });
		if (existing == points.end())
			outPoints[count++] = candidate;
		else if (Deeper(candidate, *existing))
			*existing = candidate;
	}
	return count;
}
} // namespace

ContactManifold Assemble(const ShapePair &inPair, const Candidates &inCandidates, Vec3 inWorldNormal)
{
	if (inCandidates.mCount == 0)
		return {};

	std::array<Candidate, 8> points{};
	const std::size_t		 count = CopyUniqueCandidates(inCandidates.Values(), points);
	const Hull				 hull = Reduce({points.data(), count});

	ContactManifold result;
	result.mNormal = Unit(inWorldNormal);
	for (Index i = 0; i < hull.mCount; ++i)
	{
		const Candidate &source = points[hull.mIndices[i]];
		const Vec3		 anchorA = Checked(inPair.mQuery.mA.mBodyFromShape.TransformPoint(source.mLocalA));
		const Vec3		 anchorB = Checked(inPair.mQuery.mB.mBodyFromShape.TransformPoint(source.mLocalB));
		result.mPoints[result.mCount++] = {
			Checked(inPair.mQuery.mA.mWorldFromBody.TransformPoint(anchorA)),
			Checked(inPair.mQuery.mB.mWorldFromBody.TransformPoint(anchorB)),
			anchorA, anchorB, source.mGap, source.mFeature};
	}
	std::sort(result.mPoints.begin(), result.mPoints.begin() + result.mCount, [](const ContactPoint &inA, const ContactPoint &inB)
			  { return inA.mFeatureId < inB.mFeatureId; });
	return result;
}
} // namespace HibikiPhysics::NarrowPhaseDetail
