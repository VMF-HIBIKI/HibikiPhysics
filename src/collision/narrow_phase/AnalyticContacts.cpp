#include "NarrowPhaseInternal.h"

namespace HibikiPhysics::NarrowPhaseDetail
{
namespace
{
double DistanceGap(Vec3 inOffset, double inRadiusA, double inRadiusB = 0)
{
	const double larger = std::max(inRadiusA, inRadiusB), smaller = std::min(inRadiusA, inRadiusB);
	const double distance = inOffset.Length();
	if (std::isfinite(distance))
		return Checked(distance - larger - smaller);
	return Checked(2 * ((0.5 * inOffset).Length() - 0.5 * larger - 0.5 * smaller));
}

Vec3 ClampToBox(Vec3 inPoint, const HalfExtents &inHalf)
{
	return {std::clamp(inPoint.mX, -inHalf[0], inHalf[0]), std::clamp(inPoint.mY, -inHalf[1], inHalf[1]),
			std::clamp(inPoint.mZ, -inHalf[2], inHalf[2])};
}

Vec3 ComponentProducts(Vec3 inA, Vec3 inB)
{
	return {inA.mX * inB.mX, inA.mY * inB.mY, inA.mZ * inB.mZ};
}

double CompensatedDotDifference(Vec3 inA, Vec3 inB, Vec3 inProducts, double inReference)
{
	const double xy = inProducts.mX + inProducts.mY;
	const double xyz = xy + inProducts.mZ;
	const double difference = xyz - inReference;
	// Explicit fused operations recover the individual product residuals under strict floating point.
	const double correction = std::fma(inA.mX, inB.mX, -inProducts.mX) +
							  std::fma(inA.mY, inB.mY, -inProducts.mY) + std::fma(inA.mZ, inB.mZ, -inProducts.mZ) +
							  SumResidual(inProducts.mX, inProducts.mY, xy) + SumResidual(xy, inProducts.mZ, xyz) +
							  SumResidual(xyz, -inReference, difference);
	return difference + correction;
}

double HalfUlp(double inValue)
{
	if (inValue == 0)
		return 0;
	return std::scalbn(1.0, std::ilogb(std::abs(inValue)) - std::numeric_limits<double>::digits);
}

Vec3 WorldPlacementError(const ShapePair &inPair)
{
	const auto &a = inPair.mQuery.mA, &b = inPair.mQuery.mB;
	const Vec3	originA = a.mWorldFromBody.GetPosition(), originB = b.mWorldFromBody.GetPosition();
	const Vec3	offsetA = a.mWorldFromBody.TransformDirection(a.mBodyFromShape.GetPosition());
	const Vec3	offsetB = b.mWorldFromBody.TransformDirection(b.mBodyFromShape.GetPosition());
	const auto	quantization = [](double a, double b)
	{ return a == b ? 0.0 : HalfUlp(a) + HalfUlp(b); };
	const auto componentError = [&](std::size_t i)
	{
		// CentreDelta expands all four signed terms with FastTwoSum. A zero
		// expansion contributes no uncertainty from the scale of its operands.
		if (Component(inPair.mDelta, i) == 0 && Component(inPair.mDeltaRoundoff, i) == 0)
			return 0.0;
		// In a shared translated frame only the differing offsets determine
		// the grid. Otherwise use the positions after composing each shape.
		if (Component(originA, i) == Component(originB, i))
			return quantization(Component(offsetA, i), Component(offsetB, i));
		if (Component(offsetA, i) == Component(offsetB, i))
			return quantization(Component(originA, i), Component(originB, i));
		return quantization(Component(inPair.mWorldA.GetPosition(), i), Component(inPair.mWorldB.GetPosition(), i));
	};
	return {componentError(0), componentError(1), componentError(2)};
}

struct BoxAxisDistance
{
	double mDistance, mBoundaryError;
};

double RotationInputError(Vec3 inBasis, Vec3 inDelta, double inRoundoffFactor)
{
	// Measure the departure from the nearest signed coordinate axis. The
	// exact unit component of a nearly aligned projection adds no mixing error.
	std::size_t dominant = 0;
	for (std::size_t i = 1; i < 3; ++i)
		if (std::abs(Component(inBasis, i)) > std::abs(Component(inBasis, dominant)))
			dominant = i;

	double error = 0;
	for (std::size_t i = 0; i < 3; ++i)
	{
		const double weight = std::abs(Component(inBasis, i));
		const double mixing = i == dominant ? std::abs(1 - weight) : weight;
		const double coefficientError = weight == 1 ? 0 : HalfUlp(weight);
		error += (inRoundoffFactor * mixing + coefficientError) * std::abs(Component(inDelta, i));
	}
	return error;
}

BoxAxisDistance DistanceToBoxFace(const ShapePair &inPair, const std::array<Vec3, 3> &inAxes, std::size_t inAxis,
								  Vec3 inCentre, Vec3 inWorldPlacementError, double inHalf)
{
	const double coordinate = Component(inCentre, inAxis);
	const double distance = std::abs(coordinate) - inHalf;
	const Vec3	 basis = inAxes[inAxis];
	const Vec3	 delta = inPair.mDelta;
	const Vec3	 weights{std::abs(basis.mX), std::abs(basis.mY), std::abs(basis.mZ)};
	const double sumError = weights.Dot(inPair.mDeltaRoundoff);
	// Only use uncertainty to resolve a local feature if it retains at least
	// half the precision of both the face coordinate and the half extent.
	const double localLimit = std::ldexp(std::min(std::abs(coordinate), inHalf), -(std::numeric_limits<double>::digits / 2));
	const int	 nonzero = (basis.mX != 0) + (basis.mY != 0) + (basis.mZ != 0);
	if (nonzero == 1 && MaxAbs(basis) == 1)
	{
		const std::size_t i = basis.mX != 0 ? 0 : (basis.mY != 0 ? 1 : 2);
		const double	  a = Component(inPair.mQuery.mA.mWorldFromBody.GetPosition(), i);
		const double	  b = Component(inPair.mQuery.mB.mWorldFromBody.GetPosition(), i);
		const double	  component = Component(delta, i);
		const double	  extent = std::copysign(inHalf, component);
		// An aligned axis needs no rotation allowance. If the body origins
		// encode this displacement, replay the placement of this very face:
		// only an actual addition residual can make it indistinguishable.
		double error = sumError;
		if (a - b == component && b + extent == a && HalfUlp(a) <= localLimit)
			error += std::abs(SumResidual(b, extent, a));
		return {distance, error <= localLimit ? error : 0.0};
	}

	constexpr double unitRoundoff = std::numeric_limits<double>::epsilon() / 2;
	constexpr double dotErrorFactor = (3 * unitRoundoff) / (1 - 3 * unitRoundoff);
	// Allow for products and sums in constructing and applying the input pose.
	constexpr double poseErrorFactor = (16 * unitRoundoff) / (1 - 16 * unitRoundoff);
	const Vec3		 terms = ComponentProducts(delta, basis);
	const double	 projectionError = dotErrorFactor * std::abs(terms.mX) +
									   dotErrorFactor * std::abs(terms.mY) + dotErrorFactor * std::abs(terms.mZ);
	const double	 rotationInputError = RotationInputError(basis, delta, poseErrorFactor);

	const double side = std::copysign(1.0, coordinate);
	const double refined = side * CompensatedDotDifference(delta, basis, terms, side * inHalf);
	// Measure the represented rotation's orthogonality defect. Its off-axis
	// contributions can be tiny even when the centre lies on a very large box.
	double roundTripError = 0;
	for (std::size_t i = 0; i < 3; ++i)
	{
		const Vec3	 other = inAxes[i];
		const double defect = CompensatedDotDifference(basis, other, ComponentProducts(basis, other), i == inAxis ? 1.0 : 0.0);
		roundTripError += std::abs(defect) * std::abs(Component(inCentre, i));
	}
	// Input translations can lose bits when the relative pose is placed in the
	// world frame. Bound that contribution separately from projection roundoff.
	const double placementError = weights.Dot(inWorldPlacementError);
	const double boundaryError = sumError + (placementError <= localLimit ? placementError : 0.0) + rotationInputError +
								 roundTripError + (8 * unitRoundoff) * projectionError;
	return {refined, boundaryError <= localLimit ? boundaryError : 0.0};
}

ContactManifold Single(const ShapePair &inPair, const Candidate &inCandidate, Vec3 inWorldNormal)
{
	Candidates points;
	points.Add(inCandidate, inPair.mQuery.mContactMargin);
	return Assemble(inPair, points, inWorldNormal);
}
} // namespace

ContactManifold SphereSphere(const ShapePair &inPair)
{
	const double radiusA = Get<Sphere>(inPair.mQuery.mA).GetRadius();
	const double radiusB = Get<Sphere>(inPair.mQuery.mB).GetRadius();
	const double gap = DistanceGap(inPair.mDelta, radiusA, radiusB);
	if (gap > inPair.mQuery.mContactMargin)
		return {};

	const Vec3 normal = MaxAbs(inPair.mDelta) == 0 ? inPair.mWorldA.TransformDirection(cAxes[0]) : Unit(inPair.mDelta);
	const Vec3 a = inPair.mWorldA.GetRotation().Inverse().Rotate(-normal) * radiusA;
	const Vec3 b = inPair.mWorldB.GetRotation().Inverse().Rotate(normal) * radiusB;
	return Single(inPair, MakeCandidate(inPair, a, b, gap, 0, 0), normal);
}

ContactManifold SphereGround(const ShapePair &inPair)
{
	const Transform aInB = inPair.AInB();
	const Vec3		centre = aInB.GetPosition();
	const double	radius = Get<Sphere>(inPair.mQuery.mA).GetRadius();
	const double	gap = Checked(centre.mZ - radius);
	if (gap > inPair.mQuery.mContactMargin)
		return {};
	const Vec3 a = aInB.GetRotation().Inverse().Rotate(-cAxes[2]) * radius;
	return Single(inPair, MakeCandidate(inPair, a, {centre.mX, centre.mY, 0}, gap, 0, 0),
				  inPair.mWorldB.TransformDirection(cAxes[2]));
}

ContactManifold SphereBox(const ShapePair &inPair)
{
	const Transform	  aInB = inPair.AInB();
	const Vec3		  centre = aInB.GetPosition();
	const double	  radius = Get<Sphere>(inPair.mQuery.mA).GetRadius();
	const HalfExtents half = Get<Box>(inPair.mQuery.mB).GetHalfExtents();
	const Vec3		  clamped = ClampToBox(centre, half);
	const Vec3		  offset = Checked(centre - clamped);
	const double	  exteriorGap = DistanceGap(offset, radius);
	// Closest-point distance determines admission before the boundary normal is selected.
	if (exteriorGap > inPair.mQuery.mContactMargin)
		return {};

	std::array			  coordinates{clamped.mX, clamped.mY, clamped.mZ};
	std::array<double, 3> signedDistances{}, errors{};
	const Vec3			  placementError = WorldPlacementError(inPair);
	const std::array	  axes{inPair.mWorldB.TransformDirection(cAxes[0]), inPair.mWorldB.TransformDirection(cAxes[1]),
							   inPair.mWorldB.TransformDirection(cAxes[2])};
	bool				  resolvedExterior = false;
	std::size_t			  firstBoundary = 3;
	for (std::size_t axis = 0; axis < 3; ++axis)
	{
		const double		  coordinate = Component(centre, axis);
		const BoxAxisDistance measured = DistanceToBoxFace(inPair, axes, axis, centre, placementError, half[axis]);
		signedDistances[axis] = measured.mDistance;
		errors[axis] = measured.mBoundaryError;
		const bool onBoundary = std::abs(measured.mDistance) <= measured.mBoundaryError;
		if (onBoundary)
		{
			firstBoundary = std::min(firstBoundary, axis);
			coordinates[axis] = std::copysign(half[axis], coordinate);
		}
		else
			resolvedExterior |= measured.mDistance > measured.mBoundaryError && Component(offset, axis) != 0;
	}

	Vec3   normal;
	Vec3   pointB = clamped;
	double gap;
	if (resolvedExterior || exteriorGap >= 0)
	{
		normal = Unit(offset);
		gap = exteriorGap;
	}
	else
	{
		// An axis used to snap the box witness also participates in the local face tie.
		std::size_t axis = firstBoundary;
		if (axis == 3)
		{
			const std::size_t nearest = std::max_element(signedDistances.begin(), signedDistances.end()) - signedDistances.begin();
			axis = 0;
			while (signedDistances[nearest] - signedDistances[axis] > errors[nearest] + errors[axis])
				++axis;
		}

		const double coordinate = Component(centre, axis);
		const double sign = coordinate < -cRoundoff * std::min(half[axis], MaxAbs(centre)) ? -1 : 1;
		normal = sign * cAxes[axis];
		coordinates[axis] = sign * half[axis];
		pointB = {coordinates[0], coordinates[1], coordinates[2]};
		gap = Checked(sign * coordinate - half[axis] - radius);
	}
	const Vec3 pointA = aInB.GetRotation().Inverse().Rotate(-normal) * radius;
	return Single(inPair, MakeCandidate(inPair, pointA, pointB, gap, 0, BoxFeature(BoundaryMask(pointB, half))),
				  inPair.mWorldB.TransformDirection(normal));
}

ContactManifold BoxGround(const ShapePair &inPair)
{
	const Transform		aInB = inPair.AInB();
	const HalfExtents	half = Get<Box>(inPair.mQuery.mA).GetHalfExtents();
	std::array<Vec3, 8> vertices;
	unsigned			lowest = 0;
	BoxMask				downward = 0;
	for (std::size_t axis = 0; axis < 3; ++axis)
	{
		const double z = aInB.TransformDirection(cAxes[axis]).mZ;
		if (std::abs(z) > cRoundoff)
			downward |= FaceMask(axis, z < 0);
	}
	for (unsigned i = 0; i < vertices.size(); ++i)
	{
		vertices[i] = Checked(aInB.TransformDirection(Vertex(half, i)));
		if (vertices[i].mZ < vertices[lowest].mZ)
			lowest = i;
	}

	Candidates points;
	for (unsigned i = 0; i < vertices.size(); ++i)
	{
		if (i != lowest && (VertexMask(i) & downward) == 0)
			continue;
		const Vec3 v = Checked(vertices[i] + aInB.GetPosition());
		points.Add(MakeCandidate(inPair, Vertex(half, i), {v.mX, v.mY, 0}, v.mZ, 19 + i, 0,
								 {vertices[i].mX, vertices[i].mY}),
				   inPair.mQuery.mContactMargin);
	}
	return Assemble(inPair, points, inPair.mWorldB.TransformDirection(cAxes[2]));
}
} // namespace HibikiPhysics::NarrowPhaseDetail
