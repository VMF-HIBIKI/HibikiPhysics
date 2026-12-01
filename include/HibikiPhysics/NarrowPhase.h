#pragma once

#include <HibikiPhysics/AnalyticShapes.h>
#include <HibikiPhysics/DenseSdfGrid.h>
#include <HibikiPhysics/DiscreteShapes.h>
#include <HibikiPhysics/ExtendedShapes.h>
#include <HibikiPhysics/HeightField.h>
#include <HibikiPhysics/Math.h>
#include <HibikiPhysics/Plugin.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <variant>

namespace HibikiPhysics
{
enum class NarrowShapeKind : std::uint8_t
{
	Sphere = 1,
	Box = 2,
	Plane = 3,
	HalfSpace = 4,
	Capsule = 5,
	ConvexHull = 6,
	TriangleMesh = 7,
	DenseSdfGrid = 8,
	RectangularPatch = 9,
	Cylinder = 10,
	Ellipsoid = 11,
	Cone = 12,
	Frustum = 13,
	TaperedCapsule = 14,
	Triangle = 15,
	HeightField = 16
};

// The referenced geometry must remain alive for the duration of Generate.
using NarrowShapeRef = std::variant<
	std::reference_wrapper<const Sphere>, std::reference_wrapper<const Box>,
	std::reference_wrapper<const Plane>, std::reference_wrapper<const HalfSpace>,
	std::reference_wrapper<const Capsule>, std::reference_wrapper<const ConvexHull>,
	std::reference_wrapper<const TriangleMesh>, std::reference_wrapper<const DenseSdfGrid>,
	std::reference_wrapper<const RectangularPatch>, std::reference_wrapper<const Cylinder>,
	std::reference_wrapper<const Ellipsoid>, std::reference_wrapper<const Cone>,
	std::reference_wrapper<const Frustum>, std::reference_wrapper<const TaperedCapsule>,
	std::reference_wrapper<const Triangle>, std::reference_wrapper<const HeightField>>;
[[nodiscard]] NarrowShapeKind KindOf(const NarrowShapeRef &inShape) noexcept;

struct NarrowPhaseShape
{
	std::size_t	   mId; // Stable instance ID, unique among active shapes in the scene.
	NarrowShapeRef mShape;
	Transform	   mWorldFromBody{};
	Transform	   mBodyFromShape{};
};

struct NarrowPhaseQuery
{
	NarrowPhaseShape mA, mB;
	double			 mContactMargin = 0; // Metres. Includes all reported points with gap <= margin.
};

using FeatureId = std::uint64_t;

struct ContactPoint
{
	Vec3	  mPointOnA{}, mPointOnB{};			// World-space surface witnesses, in metres.
	Vec3	  mLocalAnchorA{}, mLocalAnchorB{}; // Witnesses in the respective body frames.
	double	  mSignedGap{};						// dot(pointOnA - pointOnB, normal). Negative in penetration.
	FeatureId mFeatureId{};						// Stable for the same instance pair and topology within a provider.
};

struct ContactManifold
{
	std::array<ContactPoint, 4> mPoints{}; // Valid prefix, sorted by increasing feature ID.
	std::size_t					mCount{};
	Vec3						mNormal{}, mTangent1{}, mTangent2{}; // World-space, right-handed orthonormal frame with normal pointing from B toward A.
};

class NarrowPhaseProvider
{
  public:
	virtual ~NarrowPhaseProvider() = default;
	// The answer is symmetric in the two kinds. Query this before generating optional pairs.
	[[nodiscard]] virtual bool Supports(NarrowShapeKind inA, NarrowShapeKind inB) const noexcept = 0;

	// Throws invalid_argument for equal IDs, an invalid margin, or an unsupported pair.
	// CPU range failures throw overflow_error. An empty result has no geometric frame.
	[[nodiscard]] ContactManifold Generate(const NarrowPhaseQuery &inQuery) const;

  protected:
	// Inputs are ordered by (kind, ID). Return sorted points and a world unit normal.
	// Generate restores the caller's order and fills both tangents.
	[[nodiscard]] virtual ContactManifold GenerateSupported(const NarrowPhaseQuery &inQuery) const = 0;
};

[[nodiscard]] const CapabilitySlot<NarrowPhaseProvider> &NarrowPhaseSlot();
[[nodiscard]] CapabilityRegistration					 CpuNarrowPhasePlugin();
} // namespace HibikiPhysics
