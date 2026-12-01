#include <HibikiPhysics/NarrowPhase.h>
#include <Eigen/Geometry>
#include <gtest/gtest.h>
#include <algorithm>
#include <bit>
#include <limits>
#include <numbers>
#include <random>
#include <ranges>
#include <vector>

namespace
{
using namespace HibikiPhysics;
using V2 = Eigen::Vector2d;
using V3 = Eigen::Vector3d;

Eigen::Vector3d EigenPoint(Vec3 inPoint)
{
	return {inPoint.mX, inPoint.mY, inPoint.mZ};
}

Eigen::Matrix3d Rotation(const Transform &inPose)
{
	const auto [w, x, y, z] = inPose.GetRotation().ToWXYZ();
	return Eigen::Quaterniond(w, x, y, z).toRotationMatrix();
}

ContactManifold Generate(const NarrowPhaseQuery &inQuery)
{
	ContactManifold	 result;
	CapabilityConfig config;
	config.Add(CpuNarrowPhasePlugin());
	auto	   consumer = MakePlugin([&](const NarrowPhaseProvider &inProvider)
									 { result = inProvider.Generate(inQuery); }, NarrowPhaseSlot());
	const auto scope = config.Mount(consumer);
	return result;
}

void OnBox(Vec3 inLocal, const Box &inBox)
{
	const auto half = inBox.GetHalfExtents();
	const auto coordinate = EigenPoint(inLocal).cwiseAbs().eval();
	const V3   distances = V3(half[0], half[1], half[2]) - coordinate;
	EXPECT_GE(distances.minCoeff(), -1e-10);
	EXPECT_LE(distances.minCoeff(), 1e-10);
}

void CheckManifold(const NarrowPhaseQuery &inQuery, const ContactManifold &inResult)
{
	const ContactManifold reverse = Generate({inQuery.mB, inQuery.mA, inQuery.mContactMargin});
	ASSERT_EQ(inResult.mCount, reverse.mCount);
	if (inResult.mCount == 0)
		return;
	EXPECT_NEAR(inResult.mNormal.Length(), 1, 1e-12);
	EXPECT_LE((inResult.mNormal + reverse.mNormal).Length(), 1e-12);
	EXPECT_LE((inResult.mTangent1.Cross(inResult.mTangent2) - inResult.mNormal).Length(), 1e-12);
	const Box &a = std::get<std::reference_wrapper<const Box>>(inQuery.mA.mShape).get();
	for (std::size_t i = 0; i < inResult.mCount; ++i)
	{
		const ContactPoint &point = inResult.mPoints[i], &swapped = reverse.mPoints[i];
		EXPECT_EQ(point.mFeatureId, swapped.mFeatureId);
		EXPECT_EQ(point.mSignedGap, swapped.mSignedGap);
		EXPECT_LE(point.mSignedGap, inQuery.mContactMargin);
		EXPECT_LE((point.mPointOnA - swapped.mPointOnB).Length(), 1e-12);
		EXPECT_LE((point.mPointOnB - swapped.mPointOnA).Length(), 1e-12);
		if (i > 0)
			EXPECT_LT(inResult.mPoints[i - 1].mFeatureId, point.mFeatureId);
		EXPECT_LE((point.mPointOnA - inQuery.mA.mWorldFromBody.TransformPoint(point.mLocalAnchorA)).Length(), 1e-12);
		EXPECT_LE((point.mPointOnB - inQuery.mB.mWorldFromBody.TransformPoint(point.mLocalAnchorB)).Length(), 1e-12);
		EXPECT_NEAR((point.mPointOnA - point.mPointOnB).Dot(inResult.mNormal), point.mSignedGap, 1e-10);
		OnBox(inQuery.mA.mBodyFromShape.Inverse().TransformPoint(point.mLocalAnchorA), a);
		const Vec3 localB = inQuery.mB.mBodyFromShape.Inverse().TransformPoint(point.mLocalAnchorB);
		if (KindOf(inQuery.mB.mShape) == NarrowShapeKind::Box)
			OnBox(localB, std::get<std::reference_wrapper<const Box>>(inQuery.mB.mShape).get());
		else
			EXPECT_NEAR(localB.mZ, 0, 1e-12);
	}
}

std::array<V2, 4> Rectangle(V2 inHalf, double inAngle, V2 inCentre)
{
	const Eigen::Rotation2Dd rotation(inAngle);
	return {inCentre + rotation * V2(-inHalf.x(), -inHalf.y()), inCentre + rotation * V2(inHalf.x(), -inHalf.y()),
			inCentre + rotation * V2(inHalf.x(), inHalf.y()), inCentre + rotation * V2(-inHalf.x(), inHalf.y())};
}

bool Inside(V2 inPoint, const std::array<V2, 4> &inRectangle)
{
	for (std::size_t i = 0; i < 4; ++i)
	{
		const V2 edge = inRectangle[(i + 1) % 4] - inRectangle[i];
		const V2 d = inPoint - inRectangle[i];
		if (edge.x() * d.y() - edge.y() * d.x() < -1e-12)
			return false;
	}
	return true;
}

std::vector<V2> IntersectRectangles(const std::array<V2, 4> &inA, const std::array<V2, 4> &inB)
{
	std::vector<V2> points;
	for (const V2 &point : inA)
		if (Inside(point, inB))
			points.push_back(point);
	for (const V2 &point : inB)
		if (Inside(point, inA))
			points.push_back(point);
	for (std::size_t i = 0; i < 4; ++i)
		for (std::size_t j = 0; j < 4; ++j)
		{
			// Intersect the original segments directly by a two-parameter linear solve.
			Eigen::Matrix2d edges;
			edges.col(0) = inA[(i + 1) % 4] - inA[i];
			edges.col(1) = inB[j] - inB[(j + 1) % 4];
			if (std::abs(edges.determinant()) < 1e-12)
				continue;
			const V2 t = edges.inverse() * (inB[j] - inA[i]);
			if (t.minCoeff() >= 0 && t.maxCoeff() <= 1)
				points.push_back(inA[i] + t.x() * edges.col(0));
		}
	return points;
}

double Area(std::array<V2, 4> inPoints)
{
	V2 average = V2::Zero();
	for (const V2 &point : inPoints)
		average += point / 4;
	std::sort(inPoints.begin(), inPoints.end(), [&](const V2 &inA, const V2 &inB)
			  { return std::atan2(inA.y() - average.y(), inA.x() - average.x()) < std::atan2(inB.y() - average.y(), inB.x() - average.x()); });
	double area = 0;
	for (std::size_t i = 0; i < 4; ++i)
	{
		const V2 &a = inPoints[i], &b = inPoints[(i + 1) % 4];
		area += a.x() * b.y() - a.y() * b.x();
	}
	return 0.5 * area;
}

std::array<V2, 4> Projection(const ContactManifold &inManifold)
{
	std::array<V2, 4> projection{};
	for (std::size_t i = 0; i < projection.size(); ++i)
	{
		const Vec3 p = inManifold.mPoints[i].mPointOnA;
		projection[i] = {p.mX, p.mY};
	}
	return projection;
}

TEST(BoxManifold, ParallelFacesMarginContainmentAndDegeneracy)
{
	const Box box{{1, 1, 1}}, small{{0.25, 0.25, 0.25}};
	for (double gap : {0.125, 0.0, -0.125, -1.75})
	{
		SCOPED_TRACE(gap);
		NarrowPhaseQuery query{{0, std::cref(box)}, {7, std::cref(box), {{0, 0, 2 + gap}, {}}}};
		for (double margin : {0.0, std::max(0.0, std::nextafter(gap, 0.0)), std::max(0.0, gap), 0.25})
		{
			query.mContactMargin = margin;
			const auto result = Generate(query);
			ASSERT_EQ(result.mCount, gap <= margin ? 4U : 0U);
			CheckManifold(query, result);
			for (std::size_t i = 0; i < result.mCount; ++i)
			{
				EXPECT_DOUBLE_EQ(result.mPoints[i].mSignedGap, gap);
				EXPECT_DOUBLE_EQ(result.mPoints[i].mPointOnA.mZ, 1);
				EXPECT_DOUBLE_EQ(result.mPoints[i].mPointOnB.mZ, 1 + gap);
			}
		}
	}

	for (const Vec3 offset : {Vec3{}, Vec3{0.25, 0, 0}})
	{
		const NarrowPhaseQuery query{{0, std::cref(box)}, {7, std::cref(small), {offset, {}}}};
		const auto			   result = Generate(query);
		ASSERT_EQ(result.mCount, 4U);
		CheckManifold(query, result);
		EXPECT_DOUBLE_EQ(result.mNormal.mX, offset.mX == 0 ? 1 : -1);
		EXPECT_DOUBLE_EQ(result.mPoints[0].mSignedGap, -1.25 + offset.mX);
	}

	for (double z : {0., 2.})
	{
		const NarrowPhaseQuery query{{0, std::cref(box)}, {7, std::cref(box), {{2, 2, z}, {}}}};
		const auto			   result = Generate(query);
		ASSERT_EQ(result.mCount, z == 0 ? 2U : 1U);
		CheckManifold(query, result);
		EXPECT_EQ(result.mPoints[0].mSignedGap, 0);
	}
}

TEST(BoxManifold, DiagonalMarginUsesEuclideanDistance)
{
	const Box		 box{{1, 1, 1}};
	NarrowPhaseQuery query{{0, std::cref(box)}, {72, std::cref(box), {{2.08, 2.08, 0}, {}}}, 0.10};
	EXPECT_EQ(Generate(query).mCount, 0U);
	query.mContactMargin = 0.12;
	const auto result = Generate(query);
	ASSERT_EQ(result.mCount, 1U);
	CheckManifold(query, result);
	EXPECT_NEAR(result.mPoints[0].mSignedGap, std::hypot(0.08, 0.08), 1e-12);
	EXPECT_LE((EigenPoint(result.mNormal) - V3(-1, -1, 0).normalized()).norm(), 1e-12);
}

TEST(BoxManifold, TinySeparationAndThinFaceKeepTheirGapSign)
{
	const Box		 unit{{1, 1, 1}}, thin{{1e-17, 0.5, 0.5}};
	const double	 separated = std::nextafter(2.0, 3.0);
	NarrowPhaseQuery query{{0, std::cref(unit)}, {72, std::cref(unit), {{separated, 0, 0}, {}}}};
	EXPECT_EQ(Generate(query).mCount, 0U);
	query.mContactMargin = separated - 2;
	const auto speculative = Generate(query);
	ASSERT_EQ(speculative.mCount, 4U);
	EXPECT_EQ(speculative.mPoints[0].mSignedGap, query.mContactMargin);

	query = {{0, std::cref(unit)}, {72, std::cref(thin), {{1, 0, 0}, {}}}};
	for (bool thinFirst : {false, true})
	{
		query.mA.mId = thinFirst ? 72 : 0;
		query.mB.mId = thinFirst ? 0 : 72;
		const auto result = Generate(query);
		ASSERT_EQ(result.mCount, 4U);
		CheckManifold(query, result);
		for (std::size_t i = 0; i < result.mCount; ++i)
			EXPECT_EQ(result.mPoints[i].mSignedGap, -1e-17);
	}
}

TEST(BoxManifold, ClippingAgreesWithIndependentPolygonAndMaximumArea)
{
	const Box a{{1, 1, 0.5}}, b{{1, 1, 0.5}};
	for (const V2 &offset : {V2(0, 0), V2(0.2, -0.13), V2(0.39, 0.14)})
	{
		const double angle = 0.56;
		SCOPED_TRACE(offset.transpose());
		const NarrowPhaseQuery query{{0, std::cref(a)}, {7, std::cref(b), {{offset.x(), offset.y(), 0.95}, Quat::FromAxisAngle({0, 0, 1}, angle)}}};
		const auto			   result = Generate(query);
		ASSERT_EQ(result.mCount, 4U);
		CheckManifold(query, result);
		const auto polygon = IntersectRectangles(Rectangle({1, 1}, 0, {0, 0}), Rectangle({1, 1}, angle, offset));
		ASSERT_GE(polygon.size(), 5U);
		ASSERT_LE(polygon.size(), 8U);
		double maxArea = 0;
		for (std::size_t i = 0; i < polygon.size(); ++i)
			for (std::size_t j = i + 1; j < polygon.size(); ++j)
				for (std::size_t k = j + 1; k < polygon.size(); ++k)
					for (std::size_t l = k + 1; l < polygon.size(); ++l)
						maxArea = std::max(maxArea, Area({polygon[i], polygon[j], polygon[k], polygon[l]}));

		const auto projection = Projection(result);
		EXPECT_NEAR(Area(projection), maxArea, 1e-10);
		for (std::size_t i = 0; i < projection.size(); ++i)
		{
			EXPECT_TRUE(std::ranges::any_of(polygon, [&](const V2 &inPoint)
											{ return (inPoint - projection[i]).norm() <= 1e-10; }));
			const auto &point = result.mPoints[i];
			EXPECT_NEAR(point.mSignedGap, -0.05, 1e-10);
			EXPECT_LE((point.mPointOnA - point.mPointOnB - point.mSignedGap * result.mNormal).Length(), 1e-10);
		}
		// A second independent enumeration uses the exact axis-aligned embeddings to check the 3D witnesses.
		EXPECT_LE((result.mNormal - Vec3{0, 0, -1}).Length(), 1e-12);
	}
}

TEST(BoxManifold, EqualAreaSelectionUsesFeatureOrderAfterRigidMotion)
{
	constexpr double	   angle = 0.56;
	const Box			   box{{1, 1, 0.5}};
	const NarrowPhaseQuery base{{0, std::cref(box)}, {7, std::cref(box), {{0, 0, 0.9999}, Quat::FromAxisAngle({0, 0, 1}, angle)}}};
	const auto			   polygon = IntersectRectangles(Rectangle({1, 1}, 0, {0, 0}), Rectangle({1, 1}, angle, {0, 0}));
	ASSERT_EQ(polygon.size(), 8U);
	const auto edgeCode = [](V2 inPoint, bool inTop)
	{
		const bool	   fixedX = std::abs(std::abs(inPoint.x()) - 1) < 1e-12;
		const unsigned freeAxis = fixedX ? 1u : 0u;
		const bool	   positive = inPoint[fixedX ? 0 : 1] > 0;
		return 7 + 4 * freeAxis + static_cast<unsigned>(positive) + 2 * static_cast<unsigned>(inTop);
	};
	std::array<FeatureId, 8> features{};
	for (std::size_t i = 0; i < polygon.size(); ++i)
		features[i] = (static_cast<FeatureId>(edgeCode(polygon[i], true)) << 8) |
					  edgeCode(Eigen::Rotation2Dd(-angle) * polygon[i], false);

	double													 maxArea = 0;
	std::vector<std::pair<double, std::array<FeatureId, 4>>> subsets;
	for (std::size_t i = 0; i < polygon.size(); ++i)
		for (std::size_t j = i + 1; j < polygon.size(); ++j)
			for (std::size_t k = j + 1; k < polygon.size(); ++k)
				for (std::size_t l = k + 1; l < polygon.size(); ++l)
				{
					const double area = Area({polygon[i], polygon[j], polygon[k], polygon[l]});
					auto		 ids = std::array{features[i], features[j], features[k], features[l]};
					std::ranges::sort(ids);
					subsets.emplace_back(area, ids);
					maxArea = std::max(maxArea, area);
				}
	std::array<FeatureId, 4> expected;
	expected.fill(std::numeric_limits<FeatureId>::max());
	for (const auto &[area, ids] : subsets)
		if (maxArea - area < 1e-12)
			expected = std::min(expected, ids);

	const auto original = Generate(base);
	ASSERT_EQ(original.mCount, 4U);
	const Transform	 move{{-4, 3, 8}, Quat::FromAxisAngle({1, -2, 1}, 0.7)};
	NarrowPhaseQuery transformed = base;
	transformed.mA.mWorldFromBody = move * base.mA.mWorldFromBody;
	transformed.mB.mWorldFromBody = move * base.mB.mWorldFromBody;
	const auto result = Generate(transformed);
	ASSERT_EQ(result.mCount, original.mCount);
	CheckManifold(transformed, result);
	for (std::size_t i = 0; i < result.mCount; ++i)
	{
		EXPECT_EQ(original.mPoints[i].mFeatureId & 0xffff, expected[i]);
		EXPECT_EQ(result.mPoints[i].mFeatureId, original.mPoints[i].mFeatureId);
		EXPECT_LE((result.mPoints[i].mPointOnA - move.TransformPoint(original.mPoints[i].mPointOnA)).Length(), 1e-11);
		EXPECT_LE((result.mPoints[i].mPointOnB - move.TransformPoint(original.mPoints[i].mPointOnB)).Length(), 1e-11);
	}
}

void ExpectSameBits(Vec3 inA, Vec3 inB)
{
	EXPECT_EQ(std::bit_cast<std::uint64_t>(inA.mX), std::bit_cast<std::uint64_t>(inB.mX));
	EXPECT_EQ(std::bit_cast<std::uint64_t>(inA.mY), std::bit_cast<std::uint64_t>(inB.mY));
	EXPECT_EQ(std::bit_cast<std::uint64_t>(inA.mZ), std::bit_cast<std::uint64_t>(inB.mZ));
}

TEST(BoxManifold, FourPointSupportSurvivesSmallPosePerturbations)
{
	const Box		small{{0.5, 0.6, 0.5}}, large{{2, 2, 1}};
	const HalfSpace ground;
	for (const NarrowShapeRef b : {NarrowShapeRef{std::cref(ground)}, NarrowShapeRef{std::cref(large)}})
	{
		const double		   z = KindOf(b) == NarrowShapeKind::Box ? 1.4999 : 0.4999;
		const NarrowPhaseQuery base{{73, std::cref(small), {{0, 0, z}, {}}}, {91, b}};
		const auto			   expected = Generate(base);
		ASSERT_EQ(expected.mCount, 4U);
		for (const Vec3 axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}})
			for (double delta : {-1e-7, 1e-7})
			{
				NarrowPhaseQuery query = base;
				query.mA.mWorldFromBody = {{axis.mX * delta, axis.mY * delta, z}, Quat::FromAxisAngle(axis, delta)};
				const auto perturbed = Generate(query);
				ASSERT_EQ(perturbed.mCount, 4U);
				CheckManifold(query, perturbed);
				EXPECT_NEAR(Area(Projection(perturbed)), Area(Projection(expected)), 1e-12);
				EXPECT_LE((perturbed.mNormal - expected.mNormal).Length(), 1e-7);
				for (std::size_t i = 0; i < 4; ++i)
				{
					EXPECT_EQ(perturbed.mPoints[i].mFeatureId, expected.mPoints[i].mFeatureId);
					EXPECT_LE((perturbed.mPoints[i].mPointOnA - expected.mPoints[i].mPointOnA).Length(), 1e-6);
					EXPECT_LE((perturbed.mPoints[i].mPointOnB - expected.mPoints[i].mPointOnB).Length(), 1e-6);
				}
			}
		for (int repeat = 0; repeat < 100; ++repeat)
		{
			(void)Generate({{6, std::cref(large)}, {5, std::cref(large), {{1, 1, 1}, {}}}});
			const auto again = Generate(base);
			ASSERT_EQ(again.mCount, expected.mCount);
			ExpectSameBits(again.mNormal, expected.mNormal);
			ExpectSameBits(again.mTangent1, expected.mTangent1);
			ExpectSameBits(again.mTangent2, expected.mTangent2);
			for (std::size_t i = 0; i < again.mCount; ++i)
			{
				const auto &a = again.mPoints[i], &e = expected.mPoints[i];
				EXPECT_EQ(a.mFeatureId, e.mFeatureId);
				EXPECT_EQ(std::bit_cast<std::uint64_t>(a.mSignedGap), std::bit_cast<std::uint64_t>(e.mSignedGap));
				ExpectSameBits(a.mPointOnA, e.mPointOnA);
				ExpectSameBits(a.mPointOnB, e.mPointOnB);
				ExpectSameBits(a.mLocalAnchorA, e.mLocalAnchorA);
				ExpectSameBits(a.mLocalAnchorB, e.mLocalAnchorB);
			}
		}
	}
}

TEST(BoxManifold, GroundVertexAndEdgeSupport)
{
	const Box	box{{1, 1, 1}};
	const Plane plane;
	for (const Vec3 axis : {Vec3{1, 0, 0}, Vec3{1, 1, 0}})
	{
		const Quat			   rotation = Quat::FromAxisAngle(axis, 0.4);
		const double		   bottom = -std::abs(rotation.Rotate({1, 0, 0}).mZ) - std::abs(rotation.Rotate({0, 1, 0}).mZ) - std::abs(rotation.Rotate({0, 0, 1}).mZ);
		const NarrowPhaseQuery query{{0, std::cref(box), {{0, 0, -bottom - 1e-3}, rotation}}, {91, std::cref(plane)}};
		const auto			   result = Generate(query);
		ASSERT_EQ(result.mCount, axis.mY == 0 ? 2U : 1U);
		CheckManifold(query, result);
		for (std::size_t i = 0; i < result.mCount; ++i)
			EXPECT_NEAR(result.mPoints[i].mSignedGap, -1e-3, 1e-12);
	}
}

TEST(BoxManifold, DeepGroundSupportMaximizesAreaAndKeepsThinFaces)
{
	const Box			   box{{1, 0.8, 0.6}};
	const HalfSpace		   ground;
	const Transform		   pose{{0, 0, -4}, Quat::FromAxisAngle({1, 2, 0.7}, 0.63)};
	const NarrowPhaseQuery query{{9, std::cref(box), pose}, {6, std::cref(ground)}};
	const auto			   result = Generate(query);
	ASSERT_EQ(result.mCount, 4U);
	CheckManifold(query, result);
	std::array<V2, 8> vertices;
	for (std::size_t i = 0; i < vertices.size(); ++i)
	{
		const V3 world = Rotation(pose) * V3((i & 1) != 0 ? 1 : -1, (i & 2) != 0 ? 0.8 : -0.8, (i & 4) != 0 ? 0.6 : -0.6);
		vertices[i] = world.head<2>();
	}
	double maximum = 0;
	for (std::size_t i = 0; i < vertices.size(); ++i)
		for (std::size_t j = i + 1; j < vertices.size(); ++j)
			for (std::size_t k = j + 1; k < vertices.size(); ++k)
				for (std::size_t l = k + 1; l < vertices.size(); ++l)
					maximum = std::max(maximum, Area({vertices[i], vertices[j], vertices[k], vertices[l]}));
	EXPECT_NEAR(Area(Projection(result)), maximum, 1e-10);

	const Box  thin{{1, 1e-17, 0.5}};
	const auto lineLike = Generate({{9, std::cref(thin), {{1e100, 0, 0.25}, {}}}, {6, std::cref(ground)}});
	ASSERT_EQ(lineLike.mCount, 4U);
	for (std::size_t i = 0; i < lineLike.mCount; ++i)
		EXPECT_EQ(lineLike.mPoints[i].mSignedGap, -0.25);
}

double ProjectionGap(V3 inAxis, V3 inHalf, V3 inOffset, const Eigen::Matrix3d &inBasis)
{
	return std::abs(inOffset.dot(inAxis)) - inHalf.dot(inAxis.cwiseAbs()) -
		   inHalf.dot((inBasis.transpose() * inAxis).cwiseAbs());
}

TEST(BoxManifold, RotatedThinGroundSupportRetainsFourCorners)
{
	const Box			   box{{1e8, 2e-7, 0.5}};
	const HalfSpace		   ground;
	const NarrowPhaseQuery flat{{1, std::cref(box), {{0, 0, 0.49}, {}}}, {2, std::cref(ground)}};
	const auto			   baseline = Generate(flat);
	ASSERT_EQ(baseline.mCount, 4U);

	auto diagonal = flat;
	diagonal.mA.mWorldFromBody = {{0, 0, 0.49}, Quat::FromAxisAngle({0, 0, 1}, std::numbers::pi / 4)};
	const auto result = Generate(diagonal);
	ASSERT_EQ(result.mCount, 4U);
	CheckManifold(diagonal, result);
	for (std::size_t i = 0; i < result.mCount; ++i)
	{
		EXPECT_EQ(result.mPoints[i].mFeatureId, baseline.mPoints[i].mFeatureId);
		EXPECT_NEAR(result.mPoints[i].mSignedGap, -0.01, 1e-12);
	}
	const Vec3	 origin = result.mPoints[0].mPointOnB;
	const Vec3	 longEdge = result.mPoints[1].mPointOnB - origin;
	const Vec3	 shortEdge = result.mPoints[2].mPointOnB - origin;
	const double area = longEdge.Cross(shortEdge).Length();
	EXPECT_GT(area, 0);
	EXPECT_NEAR(area, 80, 6); // Allow rounding of the short edge in world coordinates of order 1e8 m.
}

TEST(BoxManifold, NearlyParallelLongThinBoxesCanSeparateOnCrossAxis)
{
	const Box  rod{{1e12, 1e-4, 1e-4}};
	const Quat rotation = Quat::FromAxisAngle({0, 1, 1}, 2e-15) * Quat::FromAxisAngle({1, 0, 0}, 0.3);
	const V3   half(1e12, 1e-4, 1e-4);
	const auto basis = Rotation({{}, rotation});
	const V3   cross = V3::UnitX().cross(basis.col(0));
	ASSERT_LT(cross.norm(), 32 * std::numeric_limits<double>::epsilon());
	const V3 normal = cross.normalized(), position = normal * 0.0004;
	for (Eigen::Index i = 0; i < 3; ++i)
	{
		EXPECT_LT(ProjectionGap(V3::Unit(i), half, position, basis), 0);
		EXPECT_LT(ProjectionGap(basis.col(i), half, position, basis), 0);
	}
	EXPECT_GT(ProjectionGap(normal, half, position, basis), 0);
	NarrowPhaseQuery query{{0, std::cref(rod)}, {6, std::cref(rod), {{position.x(), position.y(), position.z()}, rotation}}};
	EXPECT_EQ(Generate(query).mCount, 0U);
	EXPECT_EQ(Generate({query.mB, query.mA}).mCount, 0U);
	query.mContactMargin = 0.0002;
	const auto result = Generate(query);
	ASSERT_EQ(result.mCount, 1U);
	EXPECT_NEAR(result.mPoints[0].mSignedGap, ProjectionGap(normal, half, position, basis), 1e-13);
	EXPECT_LE((EigenPoint(result.mNormal) + normal).norm(), 1e-10);
}

TEST(BoxManifold, SupportEdgesAndSkewedBoxesMatchIndependentSat)
{
	const Box		   rod{{2, 0.25, 0.25}};
	const V3		   half(2, 0.25, 0.25);
	constexpr unsigned seed = 72;
	std::mt19937	   random(seed);
	const auto		   sample = [&]
	{ return 2 * (static_cast<double>(random()) / std::mt19937::max()) - 1; };
	int edges = 0, overlaps = 0, separated = 0;
	for (int i = 0; i < 200; ++i)
	{
		const Vec3	 axis{sample(), sample(), sample()};
		const double angle = sample() * 2;
		const Vec3	 centre{sample() * 2, sample(), sample()};
		SCOPED_TRACE(testing::Message() << "seed " << seed << " sample " << i << " axis " << EigenPoint(axis).transpose() << " angle " << angle << " centre " << EigenPoint(centre).transpose());
		const Transform		  pose{centre, Quat::FromAxisAngle(axis, angle)};
		const Eigen::Matrix3d basis = Rotation(pose);
		const V3			  offset = EigenPoint(centre);
		double				  face = -100, edge = -100;
		V3					  edgeNormal = V3::Zero();
		for (Eigen::Index a = 0; a < 3; ++a)
		{
			face = std::max({face, ProjectionGap(V3::Unit(a), half, offset, basis), ProjectionGap(basis.col(a), half, offset, basis)});
			for (Eigen::Index b = 0; b < 3; ++b)
			{
				const V3	 cross = V3::Unit(a).cross(basis.col(b)).normalized();
				const double gap = ProjectionGap(cross, half, offset, basis);
				if (gap > edge)
				{
					edge = gap;
					edgeNormal = offset.dot(cross) > 0 ? -cross : cross;
				}
			}
		}
		const NarrowPhaseQuery query{{0, std::cref(rod)}, {6, std::cref(rod), pose}};
		const auto			   result = Generate(query);
		if (std::max(face, edge) > 0)
		{
			++separated;
			EXPECT_EQ(result.mCount, 0U);
			continue;
		}
		++overlaps;
		ASSERT_GT(result.mCount, 0U);
		CheckManifold(query, result);
		if (edge <= face + 1e-9)
			continue;
		++edges;
		ASSERT_EQ(result.mCount, 1U);
		EXPECT_LE((EigenPoint(result.mNormal) - edgeNormal).norm(), 1e-10);
		const auto &contact = result.mPoints[0];
		EXPECT_NEAR(contact.mSignedGap, edge, 1e-10);
		EXPECT_LE((contact.mPointOnA - contact.mPointOnB - edge * result.mNormal).Length(), 1e-10);
	}
	EXPECT_GT(separated, 30);
	EXPECT_GT(overlaps, 30);
	EXPECT_GT(edges, 10);
}

TEST(BoxManifold, SurfaceWitnessesNearTheSeparationBoundary)
{
	const Box		   box{{1, 1, 1}}, narrow{{0.75, 0.4, 0.2}};
	const V3		   aHalf(1, 1, 1), bHalf(0.75, 0.4, 0.2);
	constexpr unsigned seed = 7201;
	std::mt19937	   random(seed);
	const auto		   sample = [&]
	{ return 2 * (static_cast<double>(random()) / std::mt19937::max()) - 1; };
	for (int i = 0; i < 200; ++i)
	{
		const Vec3	 axis{sample(), sample(), sample()};
		const double angle = sample() * 3;
		const Quat	 orientation = Quat::FromAxisAngle(axis, angle);
		const V3	 direction = V3{sample(), sample(), sample()}.normalized();
		const auto	 basis = Rotation({{}, orientation});
		double		 limit = std::numeric_limits<double>::infinity();
		const auto	 applyAxis = [&](V3 inAxis)
		{
			const double movement = std::abs(inAxis.dot(direction));
			if (movement > 1e-12)
			{
				const double reach = aHalf.dot(inAxis.cwiseAbs()) + bHalf.dot((basis.transpose() * inAxis).cwiseAbs());
				limit = std::min(limit, reach / movement);
			}
		};
		for (Eigen::Index j = 0; j < 3; ++j)
		{
			applyAxis(V3::Unit(j));
			applyAxis(basis.col(j));
			for (Eigen::Index k = 0; k < 3; ++k)
				applyAxis(V3::Unit(j).cross(basis.col(k)).normalized());
		}
		for (double offset : {-1e-11, -4e-16, 0.0, 1e-11})
		{
			const Vec3 centre{direction.x() * (limit + offset), direction.y() * (limit + offset), direction.z() * (limit + offset)};
			SCOPED_TRACE(testing::Message() << "seed " << seed << " sample " << i << " axis " << EigenPoint(axis).transpose()
											<< " angle " << angle << " centre " << EigenPoint(centre).transpose() << " offset " << offset);
			const NarrowPhaseQuery query{{0, std::cref(box)}, {9, std::cref(narrow), {centre, orientation}}};
			const auto			   result = Generate(query);
			if (offset <= -1e-11)
				EXPECT_GT(result.mCount, 0U);
			else if (offset >= 1e-11)
				EXPECT_EQ(result.mCount, 0U);
			CheckManifold(query, result);
			for (std::size_t j = 0; j < result.mCount; ++j)
				EXPECT_GE(result.mPoints[j].mSignedGap, -1.01e-11);
		}
	}
}
} // namespace
