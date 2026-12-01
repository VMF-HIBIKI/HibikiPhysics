#pragma once

#include <HibikiPhysics/NarrowPhase.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <stdexcept>

namespace HibikiPhysics::NarrowPhaseDetail
{
inline constexpr double				 cRoundoff = 32 * std::numeric_limits<double>::epsilon();
inline constexpr std::array<Vec3, 3> cAxes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

inline double Component(Vec3 inVector, std::size_t inAxis)
{
	return std::array{inVector.mX, inVector.mY, inVector.mZ}[inAxis];
}

inline double MaxAbs(Vec3 inVector)
{
	return std::max({std::abs(inVector.mX), std::abs(inVector.mY), std::abs(inVector.mZ)});
}

inline double SumResidual(double inA, double inB, double inSum)
{
	if (std::abs(inA) < std::abs(inB))
		std::swap(inA, inB);
	return inB - (inSum - inA);
}

inline double Checked(double inValue)
{
	if (!std::isfinite(inValue))
		throw std::overflow_error("Narrow phase scalar is outside the finite range");
	return inValue;
}

inline Vec3 Checked(Vec3 inVector)
{
	if (!std::isfinite(inVector.mX) || !std::isfinite(inVector.mY) || !std::isfinite(inVector.mZ))
		throw std::overflow_error("Narrow phase point or direction is outside the finite range");
	return inVector;
}

inline Vec3 Divide(Vec3 inVector, double inDivisor)
{
	return {inVector.mX / inDivisor, inVector.mY / inDivisor, inVector.mZ / inDivisor};
}

inline Vec3 Unit(Vec3 inVector)
{
	const Vec3 scaled = Divide(inVector, MaxAbs(Checked(inVector)));
	return Checked(Divide(scaled, scaled.Length()));
}

template <class Shape>
const Shape &Get(const NarrowPhaseShape &inShape)
{
	return std::get<std::reference_wrapper<const Shape>>(inShape.mShape).get();
}

using HalfExtents = std::array<double, 3>;
using BoxMask = unsigned; // One bit per local face, negative then positive on each axis.

inline BoxMask FaceMask(std::size_t inAxis, bool inPositive)
{
	return 1u << (2 * inAxis + static_cast<unsigned>(inPositive));
}

inline BoxMask VertexMask(unsigned inSigns)
{
	return FaceMask(0, (inSigns & 1u) != 0) | FaceMask(1, (inSigns & 2u) != 0) | FaceMask(2, (inSigns & 4u) != 0);
}

inline Vec3 Vertex(const HalfExtents &inHalf, unsigned inSigns)
{
	return {(inSigns & 1u) != 0 ? inHalf[0] : -inHalf[0],
			(inSigns & 2u) != 0 ? inHalf[1] : -inHalf[1],
			(inSigns & 4u) != 0 ? inHalf[2] : -inHalf[2]};
}

BoxMask	 BoundaryMask(Vec3 inPoint, const HalfExtents &inHalf, double inRelativeError = 0);
unsigned BoxFeature(BoxMask inMask);

struct ShapePair
{
	explicit ShapePair(const NarrowPhaseQuery &inQuery);
	// A expressed in B and B expressed in A. Form the translation from the centre difference first.
	[[nodiscard]] Transform AInB() const;
	[[nodiscard]] Transform BInA() const;

	const NarrowPhaseQuery &mQuery;
	Transform				mWorldA, mWorldB;
	Vec3					mDelta;			// World centre of A minus world centre of B.
	Vec3					mDeltaRoundoff; // Componentwise error from summing the four represented translation terms.
	FeatureId				mFeaturePrefix;
};

struct Candidate
{
	Vec3				  mLocalA, mLocalB; // Shape-local witnesses.
	double				  mGap;
	FeatureId			  mFeature;
	std::array<double, 2> mProjection{};
};

struct Candidates
{
	void									 Add(Candidate inCandidate, double inMargin);
	std::array<Candidate, 8>				 mValues{};
	std::size_t								 mCount{};
	[[nodiscard]] std::span<const Candidate> Values() const { return {mValues.data(), mCount}; }
};

Candidate		MakeCandidate(const ShapePair &inPair, Vec3 inLocalA, Vec3 inLocalB, double inGap,
							  unsigned inFeatureA, unsigned inFeatureB, std::array<double, 2> inProjection = {});
ContactManifold Assemble(const ShapePair &inPair, const Candidates &inCandidates, Vec3 inWorldNormal);
ContactManifold SphereSphere(const ShapePair &inPair);
ContactManifold SphereGround(const ShapePair &inPair);
ContactManifold SphereBox(const ShapePair &inPair);
ContactManifold BoxGround(const ShapePair &inPair);
ContactManifold BoxBox(const ShapePair &inPair);
} // namespace HibikiPhysics::NarrowPhaseDetail
