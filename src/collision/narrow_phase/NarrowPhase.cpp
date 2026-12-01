#include "NarrowPhaseInternal.h"

#include <memory>
#include <string>
#include <string_view>
#include <tuple>

namespace HibikiPhysics
{
namespace
{
using Kind = NarrowShapeKind;

// Each alternative maps by its C++ type. The order of NarrowShapeRef is independent of protocol values.
template <class Shape>
struct ShapeKind;

#define HIBIKI_NARROW_KIND(Shape)                  \
	template <>                                    \
	struct ShapeKind<Shape>                        \
	{                                              \
		static constexpr Kind cKind = Kind::Shape; \
	}
HIBIKI_NARROW_KIND(Sphere);
HIBIKI_NARROW_KIND(Box);
HIBIKI_NARROW_KIND(Plane);
HIBIKI_NARROW_KIND(HalfSpace);
HIBIKI_NARROW_KIND(Capsule);
HIBIKI_NARROW_KIND(ConvexHull);
HIBIKI_NARROW_KIND(TriangleMesh);
HIBIKI_NARROW_KIND(DenseSdfGrid);
HIBIKI_NARROW_KIND(RectangularPatch);
HIBIKI_NARROW_KIND(Cylinder);
HIBIKI_NARROW_KIND(Ellipsoid);
HIBIKI_NARROW_KIND(Cone);
HIBIKI_NARROW_KIND(Frustum);
HIBIKI_NARROW_KIND(TaperedCapsule);
HIBIKI_NARROW_KIND(Triangle);
HIBIKI_NARROW_KIND(HeightField);
#undef HIBIKI_NARROW_KIND

std::string_view KindName(Kind inKind)
{
	switch (inKind)
	{
	case Kind::Sphere:
		return "Sphere";
	case Kind::Box:
		return "Box";
	case Kind::Plane:
		return "Plane";
	case Kind::HalfSpace:
		return "HalfSpace";
	case Kind::Capsule:
		return "Capsule";
	case Kind::ConvexHull:
		return "ConvexHull";
	case Kind::TriangleMesh:
		return "TriangleMesh";
	case Kind::DenseSdfGrid:
		return "DenseSdfGrid";
	case Kind::RectangularPatch:
		return "RectangularPatch";
	case Kind::Cylinder:
		return "Cylinder";
	case Kind::Ellipsoid:
		return "Ellipsoid";
	case Kind::Cone:
		return "Cone";
	case Kind::Frustum:
		return "Frustum";
	case Kind::TaperedCapsule:
		return "TaperedCapsule";
	case Kind::Triangle:
		return "Triangle";
	case Kind::HeightField:
		return "HeightField";
	}
	return "Unknown";
}

using namespace NarrowPhaseDetail;
using Kernel = ContactManifold (*)(const ShapePair &);
struct Dispatch
{
	Kind   mA, mB;
	Kernel mKernel;
};

Kernel FindKernel(Kind inA, Kind inB) noexcept
{
	static constexpr std::array table{
		Dispatch{Kind::Sphere, Kind::Sphere, SphereSphere},
		Dispatch{Kind::Sphere, Kind::Box, SphereBox},
		Dispatch{Kind::Sphere, Kind::Plane, SphereGround},
		Dispatch{Kind::Sphere, Kind::HalfSpace, SphereGround},
		Dispatch{Kind::Box, Kind::Box, BoxBox},
		Dispatch{Kind::Box, Kind::Plane, BoxGround},
		Dispatch{Kind::Box, Kind::HalfSpace, BoxGround}};
	if (inB < inA)
		std::swap(inA, inB);
	for (const Dispatch &entry : table)
		if (entry.mA == inA && entry.mB == inB)
			return entry.mKernel;
	return nullptr;
}

class CpuProvider final : public NarrowPhaseProvider
{
  public:
	bool Supports(Kind inA, Kind inB) const noexcept override { return FindKernel(inA, inB) != nullptr; }

  private:
	ContactManifold GenerateSupported(const NarrowPhaseQuery &inQuery) const override
	{
		return FindKernel(KindOf(inQuery.mA.mShape), KindOf(inQuery.mB.mShape))(ShapePair(inQuery));
	}
};
} // namespace

NarrowShapeKind KindOf(const NarrowShapeRef &inShape) noexcept
{
	return std::visit([]<class Shape>(std::reference_wrapper<const Shape>)
					  { return ShapeKind<Shape>::cKind; }, inShape);
}

ContactManifold NarrowPhaseProvider::Generate(const NarrowPhaseQuery &inQuery) const
{
	if (!std::isfinite(inQuery.mContactMargin) || inQuery.mContactMargin < 0)
		throw std::invalid_argument("Narrow phase contact margin must be finite and nonnegative");
	if (inQuery.mA.mId == inQuery.mB.mId)
		throw std::invalid_argument("Narrow phase requires distinct shape instance IDs");

	const Kind a = KindOf(inQuery.mA.mShape), b = KindOf(inQuery.mB.mShape);
	if (!Supports(a, b))
		throw std::invalid_argument("Unsupported narrow phase pair " + std::string(KindName(a)) + " / " + std::string(KindName(b)));

	const bool		swapped = std::tie(b, inQuery.mB.mId) < std::tie(a, inQuery.mA.mId);
	ContactManifold result = GenerateSupported(swapped ? NarrowPhaseQuery{inQuery.mB, inQuery.mA, inQuery.mContactMargin} : inQuery);
	if (result.mCount > result.mPoints.size())
		throw std::logic_error("Narrow phase provider exceeded the manifold capacity");
	if (result.mCount == 0)
		return {};

	if (swapped)
	{
		result.mNormal = -result.mNormal;
		for (std::size_t i = 0; i < result.mCount; ++i)
		{
			std::swap(result.mPoints[i].mPointOnA, result.mPoints[i].mPointOnB);
			std::swap(result.mPoints[i].mLocalAnchorA, result.mPoints[i].mLocalAnchorB);
		}
	}

	const Vec3	n = result.mNormal;
	std::size_t axis = 0;
	for (std::size_t i = 1; i < cAxes.size(); ++i)
		if (std::abs(Component(n, i)) < std::abs(Component(n, axis)))
			axis = i;
	result.mTangent1 = Unit(cAxes[axis] - n * Component(n, axis));
	result.mTangent2 = n.Cross(result.mTangent1);
	return result;
}

const CapabilitySlot<NarrowPhaseProvider> &NarrowPhaseSlot()
{
	static const CapabilitySlot<NarrowPhaseProvider> slot("collision.narrow_phase");
	return slot;
}

CapabilityRegistration CpuNarrowPhasePlugin()
{
	return NarrowPhaseSlot().Factory("hibiki.cpu.narrow_phase", []
									 { return std::make_unique<CpuProvider>(); });
}
} // namespace HibikiPhysics
