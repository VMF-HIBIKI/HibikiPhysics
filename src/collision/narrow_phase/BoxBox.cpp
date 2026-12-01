#include "NarrowPhaseInternal.h"

#include <ranges>
#include <tuple>

namespace HibikiPhysics::NarrowPhaseDetail
{
namespace
{
constexpr std::size_t cNoAxis = 3;

Vec3 WithComponent(Vec3 inPoint, std::size_t inAxis, double inValue)
{
	std::array coordinates{inPoint.mX, inPoint.mY, inPoint.mZ};
	coordinates[inAxis] = inValue;
	return {coordinates[0], coordinates[1], coordinates[2]};
}

double AbsoluteDot(Vec3 inA, Vec3 inB)
{
	return std::abs(inA.mX * inB.mX) + std::abs(inA.mY * inB.mY) + std::abs(inA.mZ * inB.mZ);
}

struct Obb
{
	Obb(HalfExtents inHalf, Vec3 inCentre, Quat inRotation)
		: mHalf(inHalf), mCentre(inCentre), mRotation(inRotation),
		  mAxes{inRotation.Rotate(cAxes[0]), inRotation.Rotate(cAxes[1]), inRotation.Rotate(cAxes[2])} {}

	[[nodiscard]] Vec3 Direction(Vec3 inLocal) const { return mRotation.Rotate(inLocal); }
	[[nodiscard]] Vec3 LocalDirection(Vec3 inCommon) const { return mRotation.Inverse().Rotate(inCommon); }
	[[nodiscard]] Vec3 Point(Vec3 inLocal) const { return mCentre + Direction(inLocal); }
	[[nodiscard]] Vec3 LocalPoint(Vec3 inCommon) const { return LocalDirection(inCommon - mCentre); }

	HalfExtents			mHalf;
	Vec3				mCentre;
	Quat				mRotation;
	std::array<Vec3, 3> mAxes;
};

struct Axis
{
	Vec3		mNormal;
	double		mGap;
	double		mError;
	std::size_t mA, mB; // A missing index identifies a face axis on the other box.
	bool		mNearParallel;
};

bool IsFace(const Axis &inAxis)
{
	return inAxis.mA == cNoAxis || inAxis.mB == cNoAxis;
}

std::span<Axis> FindAxes(const Obb &inA, const Obb &inB, std::array<Axis, 15> &outAxes)
{
	const Vec3	delta = inA.mCentre - inB.mCentre;
	std::size_t count = 0;
	const auto	add = [&](Vec3 inDirection, std::size_t inI, std::size_t inJ, bool inNearParallel)
	{
		const bool crossAxis = inI != cNoAxis && inJ != cNoAxis;
		// A power-of-two rescale keeps the interval test meaningful for subnormal crosses.
		const int	 exponent = inNearParallel ? std::ilogb(MaxAbs(inDirection)) : 0;
		const Vec3	 projectedAxis{std::scalbn(inDirection.mX, -exponent), std::scalbn(inDirection.mY, -exponent),
								   std::scalbn(inDirection.mZ, -exponent)};
		const double sign = delta.Dot(projectedAxis);
		double		 radiusA = 0, radiusB = 0;
		for (std::size_t k = 0; k < 3; ++k)
		{
			// Exact structural zeros on the generating axes. For cross axes,
			// (e_i x b_j) dot b_k is +/- the i component of the remaining B axis.
			double projectionA = std::abs(Component(projectedAxis, k));
			double projectionB = std::abs(inB.mAxes[k].Dot(projectedAxis));
			if (inI == cNoAxis)
			{
				projectionB = k == inJ ? 1 : 0;
			}
			else if (crossAxis)
			{
				projectionA = k == inI ? 0 : projectionA;
				projectionB = k == inJ ? 0 : std::scalbn(std::abs(Component(inB.mAxes[3 - k - inJ], inI)), -exponent);
			}
			radiusA += inA.mHalf[k] * projectionA;
			radiusB += inB.mHalf[k] * projectionB;
		}
		const double error = cRoundoff * (AbsoluteDot(delta, projectedAxis) + radiusA + radiusB);
		const double rawGap = std::abs(sign) - std::max(radiusA, radiusB) - std::min(radiusA, radiusB);
		const double length = crossAxis ? projectedAxis.Length() : 1;
		const Vec3	 direction = crossAxis ? Divide(projectedAxis, length) : inDirection;
		// Normalise only after evaluating the interval test on the projected axis.
		outAxes[count++] = {
			sign < -error ? -direction : direction, Checked(rawGap / length), Checked(error / length),
			inI, inJ, inNearParallel};
	};
	// Array order is the tie-break order: A faces, B faces, then cross axes.
	for (std::size_t i = 0; i < 3; ++i)
		add(cAxes[i], i, cNoAxis, false);
	for (std::size_t j = 0; j < 3; ++j)
		add(inB.mAxes[j], cNoAxis, j, false);
	for (std::size_t i = 0; i < 3; ++i)
		for (std::size_t j = 0; j < 3; ++j)
		{
			const Vec3 cross = cAxes[i].Cross(inB.mAxes[j]);
			if (MaxAbs(cross) > 0)
				add(cross, i, j, cross.Length() <= cRoundoff);
		}
	return {outAxes.data(), count};
}

struct ClipVertex
{
	Vec3	mReference, mIncident;
	BoxMask mReferenceMask, mIncidentMask;
};

struct Polygon
{
	std::array<ClipVertex, 8> mVertices{};
	std::size_t				  mCount{};

	void Add(ClipVertex inPoint)
	{
		if (mCount > 0 && Merge(mVertices[mCount - 1], inPoint))
			return;
		if (mCount == mVertices.size())
			throw std::logic_error("Narrow phase clipping exceeded polygon capacity");
		mVertices[mCount++] = inPoint;
	}

	static bool Merge(ClipVertex &ioA, const ClipVertex &inB)
	{
		if (MaxAbs(ioA.mReference - inB.mReference) != 0 || MaxAbs(ioA.mIncident - inB.mIncident) != 0)
			return false;
		ioA.mReferenceMask |= inB.mReferenceMask;
		ioA.mIncidentMask |= inB.mIncidentMask;
		return true;
	}
};

Polygon Clip(const Polygon &inPolygon, std::size_t inAxis, double inHalf, bool inPositive)
{
	Polygon output;
	if (inPolygon.mCount == 0)
		return output;

	const double sign = inPositive ? 1 : -1;
	const auto	 distance = [&](const ClipVertex &inPoint)
	{ return inHalf - sign * Component(inPoint.mReference, inAxis); };
	const BoxMask face = FaceMask(inAxis, inPositive);
	ClipVertex	  previous = inPolygon.mVertices[inPolygon.mCount - 1];
	double		  d0 = distance(previous);
	for (std::size_t i = 0; i < inPolygon.mCount; ++i)
	{
		ClipVertex	 point = inPolygon.mVertices[i];
		const double d1 = distance(point);
		if ((d0 < 0 && d1 > 0) || (d0 > 0 && d1 < 0))
		{
			const double  t = std::clamp(d0 / (d0 - d1), 0.0, 1.0);
			const Vec3	  reference = previous.mReference + t * (point.mReference - previous.mReference);
			const Vec3	  incident = previous.mIncident + t * (point.mIncident - previous.mIncident);
			const BoxMask referenceMask = previous.mReferenceMask & point.mReferenceMask;
			const BoxMask incidentMask = previous.mIncidentMask & point.mIncidentMask;
			output.Add({WithComponent(reference, inAxis, sign * inHalf), incident, referenceMask | face, incidentMask});
		}
		if (d1 >= 0)
		{
			if (d1 == 0)
				point.mReferenceMask |= face;
			output.Add(point);
		}
		previous = point;
		d0 = d1;
	}
	if (output.mCount > 1 && Polygon::Merge(output.mVertices[0], output.mVertices[output.mCount - 1]))
		--output.mCount;
	return output;
}

struct ContactGeometry
{
	const ShapePair &mPair;
	Obb				 mA, mB;
	int				 mExponent;

	[[nodiscard]] double Metres(double inValue) const { return Checked(std::scalbn(inValue, mExponent)); }
	[[nodiscard]] Vec3	 Metres(Vec3 inValue) const
	{
		return {Metres(inValue.mX), Metres(inValue.mY), Metres(inValue.mZ)};
	}

	[[nodiscard]] Candidate Point(Vec3 inA, Vec3 inB, double inGap, BoxMask inMaskA, BoxMask inMaskB,
								  std::array<double, 2> inProjection = {}) const
	{
		return MakeCandidate(mPair, Metres(inA), Metres(inB), Metres(inGap),
							 BoxFeature(inMaskA), BoxFeature(inMaskB), inProjection);
	}

	[[nodiscard]] ContactManifold Finish(const Candidates &inPoints, Vec3 inNormal) const
	{
		return Assemble(mPair, inPoints, mPair.mWorldA.TransformDirection(inNormal));
	}
};

Candidates FaceContacts(const ContactGeometry &inGeometry, const Axis &inAxis)
{
	const bool			  referenceIsA = inAxis.mA != cNoAxis;
	const Obb			 &reference = referenceIsA ? inGeometry.mA : inGeometry.mB;
	const Obb			 &incident = referenceIsA ? inGeometry.mB : inGeometry.mA;
	const std::size_t	  axis = referenceIsA ? inAxis.mA : inAxis.mB;
	const Vec3			  outward = referenceIsA ? -inAxis.mNormal : inAxis.mNormal;
	const bool			  positive = outward.Dot(reference.mAxes[axis]) > 0;
	const double		  side = positive ? 1 : -1;
	std::array<double, 3> incidentDots{};
	for (std::size_t j = 0; j < 3; ++j)
		incidentDots[j] = outward.Dot(incident.mAxes[j]);
	const double maxDot = std::max({std::abs(incidentDots[0]), std::abs(incidentDots[1]), std::abs(incidentDots[2])});
	std::size_t	 incidentAxis = 0;
	while (maxDot - std::abs(incidentDots[incidentAxis]) > cRoundoff)
		++incidentAxis;
	const bool		  incidentPositive = incidentDots[incidentAxis] < 0;
	const std::size_t incidentU = (incidentAxis + 1) % 3, incidentV = (incidentAxis + 2) % 3;
	const Quat		  referenceFromIncident = reference.mRotation.Inverse() * incident.mRotation;
	const Vec3		  centre = reference.LocalDirection(incident.mCentre - reference.mCentre);

	Polygon polygon;
	for (unsigned corner : {0u, 1u, 3u, 2u})
	{
		const unsigned signs = (static_cast<unsigned>(incidentPositive) << incidentAxis) |
							   ((corner & 1u) << incidentU) | (((corner >> 1) & 1u) << incidentV);
		const Vec3	   point = Vertex(incident.mHalf, signs);
		polygon.Add({referenceFromIncident.Rotate(point) + centre, point, 0, VertexMask(signs)});
	}
	const std::size_t u = (axis + 1) % 3, v = (axis + 2) % 3;
	for (std::size_t tangent : {u, v})
	{
		polygon = Clip(polygon, tangent, reference.mHalf[tangent], true);
		polygon = Clip(polygon, tangent, reference.mHalf[tangent], false);
	}

	Candidates points;
	for (const ClipVertex &vertex : std::span(polygon.mVertices.data(), polygon.mCount))
	{
		const double centreHeight = side * Component(centre, axis);
		const double incidentHeight = side * Component(referenceFromIncident.Rotate(vertex.mIncident), axis);
		const double referenceHeight = reference.mHalf[axis];
		// Cancel the large terms first so a thin incident or reference face
		// retains its signed depth even next to a much larger box.
		const double gap = std::abs(incidentHeight) > referenceHeight ? (centreHeight + incidentHeight) - referenceHeight : (centreHeight - referenceHeight) + incidentHeight;
		Vec3		 referencePoint = WithComponent(vertex.mReference, axis, side * reference.mHalf[axis]);
		for (std::size_t tangent : {u, v})
			referencePoint = WithComponent(referencePoint, tangent,
										   std::clamp(Component(referencePoint, tangent), -reference.mHalf[tangent], reference.mHalf[tangent]));
		const BoxMask	 refMask = vertex.mReferenceMask | BoundaryMask(referencePoint, reference.mHalf, cRoundoff);
		const BoxMask	 incMask = vertex.mIncidentMask | BoundaryMask(vertex.mIncident, incident.mHalf, cRoundoff);
		const std::array projection{Component(referencePoint, u), Component(referencePoint, v)};
		const Candidate	 point = referenceIsA ? inGeometry.Point(referencePoint, vertex.mIncident, gap, refMask, incMask, projection) : inGeometry.Point(vertex.mIncident, referencePoint, gap, incMask, refMask, projection);
		points.Add(point, inGeometry.mPair.mQuery.mContactMargin);
	}
	return points;
}

struct Edge
{
	const Obb  &mBox;
	std::size_t mAxis;
	Vec3		mBase; // Local midpoint.
	BoxMask		mMask;

	[[nodiscard]] Vec3	  Direction() const { return mBox.mAxes[mAxis]; }
	[[nodiscard]] double  HalfLength() const { return mBox.mHalf[mAxis]; }
	[[nodiscard]] Vec3	  Point(double inParameter) const { return WithComponent(mBase, mAxis, inParameter); }
	[[nodiscard]] BoxMask Mask(double inParameter) const
	{
		return std::abs(inParameter) == HalfLength() ? mMask | FaceMask(mAxis, inParameter > 0) : mMask;
	}
};

Edge MakeEdge(const Obb &inBox, std::size_t inAxis, unsigned inSigns)
{
	const BoxMask mask = VertexMask(inSigns) & ~(3u << (2 * inAxis));
	return {inBox, inAxis, WithComponent(Vertex(inBox.mHalf, inSigns), inAxis, 0), mask};
}

Edge SupportEdge(const Obb &inBox, std::size_t inAxis, Vec3 inDirection)
{
	unsigned signs = 0;
	for (std::size_t i = 0; i < 3; ++i)
		if (i != inAxis && inDirection.Dot(inBox.mAxes[i]) > 0)
			signs |= 1u << i;
	return MakeEdge(inBox, inAxis, signs);
}

struct Witness
{
	Vec3	mA, mB, mDelta;
	BoxMask mMaskA, mMaskB;

	[[nodiscard]] double Distance() const { return mDelta.Length(); }
	[[nodiscard]] auto	 Key() const
	{
		return std::tuple{BoxFeature(mMaskA), BoxFeature(mMaskB), mA.mX, mA.mY, mA.mZ, mB.mX, mB.mY, mB.mZ};
	}
};

Witness EdgeWitness(const Edge &inA, const Edge &inB)
{
	const Vec3			   a = inA.Direction(), b = inB.Direction();
	const Vec3			   delta = inB.mBox.Point(inB.mBase) - inA.mBox.Point(inA.mBase);
	const double		   ha = inA.HalfLength(), hb = inB.HalfLength();
	std::array<Witness, 5> points{};
	std::size_t			   count = 0;
	const auto			   add = [&](double inS, double inT)
	{
		points[count++] = {inA.Point(inS), inB.Point(inT), inS * a - inT * b - delta, inA.Mask(inS), inB.Mask(inT)};
	};

	for (const double s : {-ha, ha})
		add(s, std::clamp((s * a - delta).Dot(b), -hb, hb));
	for (const double t : {-hb, hb})
		add(std::clamp((delta + t * b).Dot(a), -ha, ha), t);

	const Vec3	 cross = a.Cross(b);
	const double scale = MaxAbs(cross);
	if (scale > 0)
	{
		const Vec3	 scaled = Divide(cross, scale);
		const double length = scaled.Length();
		const Vec3	 unit = Divide(scaled, length);
		const double s = (delta.Cross(b).Dot(unit) / length) / scale;
		const double t = (delta.Cross(a).Dot(unit) / length) / scale;
		if (std::abs(s) <= ha && std::abs(t) <= hb)
		{
			// The interior stationary difference is along the common normal.
			// Project the midpoint difference directly to avoid subtracting two
			// nearly equal, potentially much longer axial offsets.
			points[count++] = {inA.Point(s), inB.Point(t), -delta.Dot(unit) * unit, inA.Mask(s), inB.Mask(t)};
		}
	}

	const auto	   choices = std::span(points.data(), count);
	const double   minimum = std::ranges::min(choices | std::views::transform(&Witness::Distance));
	const Witness *best = nullptr;
	for (const Witness &point : choices)
		if (point.Distance() - minimum <= cRoundoff * minimum && (best == nullptr || point.Key() < best->Key()))
			best = &point;
	return *best;
}

Vec3 ProjectToBox(const Obb &inBox, Vec3 inLocal)
{
	return {std::clamp(inLocal.mX, -inBox.mHalf[0], inBox.mHalf[0]),
			std::clamp(inLocal.mY, -inBox.mHalf[1], inBox.mHalf[1]),
			std::clamp(inLocal.mZ, -inBox.mHalf[2], inBox.mHalf[2])};
}

bool IntersectsBox(const Edge &inEdge, const Obb &inBox)
{
	const Vec3 midpoint = inBox.LocalPoint(inEdge.mBox.Point(inEdge.mBase));
	const Vec3 direction = inBox.LocalDirection(inEdge.Direction());
	double	   low = -inEdge.HalfLength(), high = inEdge.HalfLength();
	for (std::size_t i = 0; i < 3; ++i)
	{
		const double offset = Component(midpoint, i), slope = Component(direction, i);
		const double half = inBox.mHalf[i];
		if (slope == 0)
		{
			if (std::abs(offset) > half)
				return false;
			continue;
		}
		const double first = (-half - offset) / slope, second = (half - offset) / slope;
		low = std::max(low, std::min(first, second));
		high = std::min(high, std::max(first, second));
		if (low > high)
			return false;
	}
	return true;
}

bool EdgesIntersect(const Obb &inA, const Obb &inB)
{
	for (std::size_t i = 0; i < 3; ++i)
		for (unsigned signs = 0; signs < 8; ++signs)
			if ((signs & (1u << i)) == 0 &&
				(IntersectsBox(MakeEdge(inA, i, signs), inB) || IntersectsBox(MakeEdge(inB, i, signs), inA)))
				return true;
	return false;
}

Witness Closest(const Obb &inA, const Obb &inB, double inMargin, double inLowerBound = 0)
{
	// An optimum is a vertex projected to the other closed box, or a finite edge pair.
	std::array<Witness, 16 + 12 * 12> witnesses{};
	std::size_t						  count = 0;
	for (unsigned i = 0; i < 8; ++i)
	{
		const Vec3 a = Vertex(inA.mHalf, i), b = Vertex(inB.mHalf, i);
		const Vec3 aInB = inB.LocalPoint(inA.Point(a)), bInA = inA.LocalPoint(inB.Point(b));
		const Vec3 bLocal = ProjectToBox(inB, aInB), aLocal = ProjectToBox(inA, bInA);
		witnesses[count++] = {a, bLocal, inB.Direction(aInB - bLocal), VertexMask(i), BoundaryMask(bLocal, inB.mHalf)};
		witnesses[count++] = {aLocal, b, inA.Direction(aLocal - bInA), BoundaryMask(aLocal, inA.mHalf), VertexMask(i)};
	}
	for (std::size_t i = 0; i < 3; ++i)
		for (unsigned a = 0; a < 8; ++a)
		{
			if ((a & (1u << i)) != 0)
				continue;
			const Edge edgeA = MakeEdge(inA, i, a);
			for (std::size_t j = 0; j < 3; ++j)
				for (unsigned b = 0; b < 8; ++b)
					if ((b & (1u << j)) == 0)
						witnesses[count++] = EdgeWitness(edgeA, MakeEdge(inB, j, b));
		}

	auto choices = std::span(witnesses.data(), count) | std::views::filter([&](const Witness &inPoint)
																		   { return inLowerBound == 0 ||
																					(inPoint.mMaskA != 0 && inPoint.mMaskB != 0 && inPoint.Distance() >= inLowerBound); });
	if (choices.empty())
		throw std::overflow_error("Narrow phase could not represent a reliably separated box witness");
	const double   minimum = std::ranges::min(choices | std::views::transform(&Witness::Distance));
	const double   limit = std::max(minimum, std::min(inMargin, minimum + cRoundoff * minimum));
	const Witness *best = nullptr;
	for (const Witness &point : choices)
		if (point.Distance() <= limit && (best == nullptr || point.Key() < best->Key()))
			best = &point;
	return *best;
}

Candidates EdgeContacts(const ContactGeometry &inGeometry, const Axis &inAxis)
{
	const Witness witness = EdgeWitness(SupportEdge(inGeometry.mA, inAxis.mA, -inAxis.mNormal),
										SupportEdge(inGeometry.mB, inAxis.mB, inAxis.mNormal));
	const double  gap = witness.mDelta.Dot(inAxis.mNormal);
	Candidates	  points;
	if ((witness.mDelta - gap * inAxis.mNormal).Length() <= inAxis.mError)
		points.Add(inGeometry.Point(witness.mA, witness.mB, gap, witness.mMaskA, witness.mMaskB),
				   inGeometry.mPair.mQuery.mContactMargin);
	return points;
}

ContactManifold Separated(const ContactGeometry &inGeometry, std::span<const Axis> inAxes, const Witness &inClosest)
{
	const double distance = inClosest.Distance();
	const double margin = inGeometry.mPair.mQuery.mContactMargin;
	if (inGeometry.Metres(distance) > margin)
		return {};
	const Vec3 normal = Unit(inClosest.mDelta);
	for (const Axis &axis : inAxes)
	{
		if (!IsFace(axis) || axis.mGap <= 0 ||
			std::abs(axis.mGap - distance) > axis.mError || MaxAbs(axis.mNormal.Cross(normal)) > cRoundoff)
			continue;
		const Obb &incident = axis.mA == cNoAxis ? inGeometry.mA : inGeometry.mB;
		const bool parallel = std::ranges::any_of(incident.mAxes, [&](Vec3 inDirection)
												  { return MaxAbs(inDirection.Cross(axis.mNormal)) <= cRoundoff; });
		if (parallel)
		{
			const ContactManifold face = inGeometry.Finish(FaceContacts(inGeometry, axis), axis.mNormal);
			if (face.mCount >= 3)
				return face;
		}
	}

	Candidates points;
	points.Add(inGeometry.Point(inClosest.mA, inClosest.mB, distance, inClosest.mMaskA, inClosest.mMaskB), margin);
	return inGeometry.Finish(points, normal);
}

void SnapToSurface(Vec3 &ioPoint, BoxMask &ioMask, const HalfExtents &inHalf)
{
	if (ioMask != 0)
		return;
	std::size_t axis = 0;
	for (std::size_t i = 1; i < 3; ++i)
		if (inHalf[i] - std::abs(Component(ioPoint, i)) < inHalf[axis] - std::abs(Component(ioPoint, axis)))
			axis = i;
	const bool positive = Component(ioPoint, axis) >= 0;
	ioPoint = WithComponent(ioPoint, axis, positive ? inHalf[axis] : -inHalf[axis]);
	ioMask = BoundaryMask(ioPoint, inHalf);
}

ContactManifold AtSeparationBoundary(const ContactGeometry &inGeometry, const Axis &inAxis, double inMargin)
{
	const Vec3 shift = -inAxis.mGap * inAxis.mNormal;
	Obb		   moved = inGeometry.mA;
	moved.mCentre = shift;
	Witness touch = Closest(moved, inGeometry.mB, 0);
	if (touch.Distance() > inAxis.mError)
		throw std::overflow_error("Narrow phase could not represent the box separation boundary");

	SnapToSurface(touch.mA, touch.mMaskA, inGeometry.mA.mHalf);
	SnapToSurface(touch.mB, touch.mMaskB, inGeometry.mB.mHalf);
	const double gap = (inGeometry.mA.Point(touch.mA) - inGeometry.mB.Point(touch.mB)).Dot(inAxis.mNormal);
	Candidates	 points;
	points.Add(inGeometry.Point(touch.mA, touch.mB, gap, touch.mMaskA, touch.mMaskB), inMargin);
	return inGeometry.Finish(points, inAxis.mNormal);
}

ContactGeometry MakeGeometry(const ShapePair &inPair)
{
	const Transform bInA = inPair.BInA();
	HalfExtents		a = Get<Box>(inPair.mQuery.mA).GetHalfExtents();
	HalfExtents		b = Get<Box>(inPair.mQuery.mB).GetHalfExtents();
	Vec3			centre = bInA.GetPosition();
	const double	scale = std::max({MaxAbs(centre), a[0], a[1], a[2], b[0], b[1], b[2]});
	// Keep intermediates normal in the usual range. A power of two preserves exact axis-aligned tangencies.
	const int exponent = scale > 0x1p400 || scale < 0x1p-400 ? std::ilogb(scale) : 0;
	for (auto *half : {&a, &b})
		for (double &side : *half)
		{
			side = std::scalbn(side, -exponent);
			if (side == 0)
				throw std::overflow_error("Narrow phase box aspect ratio exceeds the working range");
		}
	centre = {std::scalbn(centre.mX, -exponent), std::scalbn(centre.mY, -exponent), std::scalbn(centre.mZ, -exponent)};
	return {inPair, Obb(a, {}, {}), Obb(b, centre, bInA.GetRotation()), exponent};
}
} // namespace

ContactManifold BoxBox(const ShapePair &inPair)
{
	const ContactGeometry		geometry = MakeGeometry(inPair);
	const double				margin = inPair.mQuery.mContactMargin;
	const double				scaledMargin = std::scalbn(margin, -geometry.mExponent);
	std::array<Axis, 15>		storage{};
	const std::span<const Axis> axes = FindAxes(geometry.mA, geometry.mB, storage);
	const auto					byGap = [](const Axis &inA, const Axis &inB)
	{ return inA.mGap < inB.mGap; };
	const Axis &strict = *std::ranges::max_element(axes, byGap);
	auto		regular = axes | std::views::filter([](const Axis &inAxis)
													{ return !inAxis.mNearParallel; });
	const Axis &best = *std::ranges::max_element(regular, byGap);
	double		lowerBound = 0;
	for (const Axis &axis : axes)
		lowerBound = std::max(lowerBound, axis.mGap - axis.mError);
	if (lowerBound > scaledMargin)
		return {};

	if (strict.mGap > 0)
	{
		const Witness closest = Closest(geometry.mA, geometry.mB, scaledMargin, lowerBound);
		if (closest.Distance() > 0 && (lowerBound > 0 || !EdgesIntersect(geometry.mA, geometry.mB)))
			return Separated(geometry, axes, closest);
	}

	const auto tryAxis = [&](const Axis &inAxis)
	{
		return IsFace(inAxis) ? FaceContacts(geometry, inAxis) : EdgeContacts(geometry, inAxis);
	};
	for (const Axis &axis : regular)
	{
		if (best.mGap - axis.mGap > std::max(best.mError, axis.mError))
			continue;
		const Candidates points = tryAxis(axis);
		if (points.mCount > 0)
			return geometry.Finish(points, axis.mNormal);
	}

	// A skipped cross axis may still define a valid separation boundary. Recheck
	// the unshifted features before using the geometric boundary construction.
	const Witness closest = Closest(geometry.mA, geometry.mB, scaledMargin);
	if (closest.Distance() > strict.mError && !EdgesIntersect(geometry.mA, geometry.mB))
		return Separated(geometry, axes, closest);
	const Candidates points = tryAxis(strict);
	if (points.mCount > 0)
		return geometry.Finish(points, strict.mNormal);
	return AtSeparationBoundary(geometry, strict, margin);
}
} // namespace HibikiPhysics::NarrowPhaseDetail
