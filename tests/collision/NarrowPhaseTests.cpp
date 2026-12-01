#include <HibikiPhysics/NarrowPhase.h>
#include <Eigen/Geometry>
#include <gtest/gtest.h>

#include <bit>
#include <limits>

namespace
{
using namespace HibikiPhysics;
using Kind = NarrowShapeKind;

Transform Pose(Vec3 inPosition)
{
	return {inPosition, {}};
}

Eigen::Vector3d EigenPoint(Vec3 inPoint)
{
	return {inPoint.mX, inPoint.mY, inPoint.mZ};
}

Eigen::Isometry3d EigenPose(const Transform &inTransform)
{
	const auto [w, x, y, z] = inTransform.GetRotation().ToWXYZ();
	Eigen::Isometry3d pose = Eigen::Isometry3d::Identity();
	pose.linear() = Eigen::Quaterniond(w, x, y, z).toRotationMatrix();
	pose.translation() = EigenPoint(inTransform.GetPosition());
	return pose;
}

void Near(Vec3 inActual, Eigen::Vector3d inExpected, double inTolerance = 1e-12)
{
	EXPECT_LE((EigenPoint(inActual) - inExpected).norm(), inTolerance);
}

class NarrowPhaseTest : public testing::Test
{
  protected:
	ContactManifold Run(const NarrowPhaseQuery &inQuery)
	{
		ContactManifold	 result;
		CapabilityConfig config;
		config.Add(CpuNarrowPhasePlugin());
		auto	   consumer = MakePlugin([&](const NarrowPhaseProvider &inProvider)
										 { result = inProvider.Generate(inQuery); }, NarrowPhaseSlot());
		const auto scope = config.Mount(consumer);
		return result;
	}

	ContactManifold Check(const NarrowPhaseQuery &inQuery, std::size_t inCount)
	{
		const auto result = Run(inQuery);
		const auto reversed = Run({inQuery.mB, inQuery.mA, inQuery.mContactMargin});
		EXPECT_EQ(result.mCount, inCount);
		EXPECT_EQ(result.mCount, reversed.mCount);
		if (result.mCount == 0 || result.mCount != reversed.mCount)
			return result;

		EXPECT_NEAR(result.mNormal.Length(), 1, 1e-12);
		EXPECT_NEAR(result.mTangent1.Length(), 1, 1e-12);
		EXPECT_NEAR(result.mTangent2.Length(), 1, 1e-12);
		EXPECT_NEAR(result.mNormal.Dot(result.mTangent1), 0, 1e-12);
		EXPECT_NEAR(result.mNormal.Dot(result.mTangent2), 0, 1e-12);
		EXPECT_NEAR(result.mTangent1.Dot(result.mTangent2), 0, 1e-12);
		Near(result.mTangent1.Cross(result.mTangent2), EigenPoint(result.mNormal));
		Near(reversed.mNormal, -EigenPoint(result.mNormal));
		Near(reversed.mTangent1, EigenPoint(result.mTangent1));
		Near(reversed.mTangent2, -EigenPoint(result.mTangent2));

		for (std::size_t i = 0; i < result.mCount; ++i)
		{
			const auto &a = result.mPoints[i], &b = reversed.mPoints[i];
			if (i > 0)
				EXPECT_LT(result.mPoints[i - 1].mFeatureId, a.mFeatureId);
			EXPECT_EQ(a.mFeatureId, b.mFeatureId);
			EXPECT_DOUBLE_EQ(a.mSignedGap, b.mSignedGap);
			EXPECT_LE(a.mSignedGap, inQuery.mContactMargin);
			EXPECT_NEAR((a.mPointOnA - a.mPointOnB).Dot(result.mNormal), a.mSignedGap, 1e-12);
			Near(a.mPointOnA, EigenPose(inQuery.mA.mWorldFromBody) * EigenPoint(a.mLocalAnchorA));
			Near(a.mPointOnB, EigenPose(inQuery.mB.mWorldFromBody) * EigenPoint(a.mLocalAnchorB));
			Near(a.mPointOnA, EigenPoint(b.mPointOnB));
			Near(a.mPointOnB, EigenPoint(b.mPointOnA));
			Near(a.mLocalAnchorA, EigenPoint(b.mLocalAnchorB));
			Near(a.mLocalAnchorB, EigenPoint(b.mLocalAnchorA));
		}
		return result;
	}

	const Sphere	mSphere{0.5};
	const Box		mBox{{1, 1, 1}};
	const Plane		mPlane;
	const HalfSpace mHalfSpace;
};

TEST_F(NarrowPhaseTest, CapabilityMatrixAndValidation)
{
	CapabilityConfig config;
	config.Add(CpuNarrowPhasePlugin());
	auto	   consumer = MakePlugin([&](const NarrowPhaseProvider &inProvider)
									 {
			for (unsigned i = 0; i <= 17; ++i)
				for (unsigned j = 0; j <= 17; ++j)
				{
					const unsigned a = std::min(i, j), b = std::max(i, j);
					const bool expected = a >= 1 && a <= 2 && b <= 4;
					EXPECT_EQ(inProvider.Supports(static_cast<Kind>(i), static_cast<Kind>(j)), expected) << i << " / " << j;
				}
			const Capsule capsule{1, 1};
			for (NarrowShapeRef a : {NarrowShapeRef{std::cref(mPlane)}, NarrowShapeRef{std::cref(mHalfSpace)}, NarrowShapeRef{std::cref(capsule)}})
				for (NarrowShapeRef b : {NarrowShapeRef{std::cref(mPlane)}, NarrowShapeRef{std::cref(mHalfSpace)}, NarrowShapeRef{std::cref(capsule)}})
					EXPECT_THROW((void)inProvider.Generate({{0, a}, {42, b}}), std::invalid_argument);
			EXPECT_THROW((void)inProvider.Generate({{0, std::cref(capsule)}, {42, std::cref(mBox)}}), std::invalid_argument);
			NarrowPhaseQuery query{{0, std::cref(mSphere)}, {0, std::cref(mSphere)}};
			EXPECT_THROW((void)inProvider.Generate(query), std::invalid_argument);
			query.mB.mId = 100;
			for (double margin : {-1.0, std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
			{
				query.mContactMargin = margin;
				EXPECT_THROW((void)inProvider.Generate(query), std::invalid_argument);
			} }, NarrowPhaseSlot());
	const auto scope = config.Mount(consumer);
	EXPECT_THROW((void)Sphere{0.0}, std::invalid_argument);
	EXPECT_THROW((void)(Box{{1, 0, 1}}), std::invalid_argument);
	EXPECT_THROW((void)(Transform{{std::numeric_limits<double>::infinity(), 0, 0}, {}}), std::invalid_argument);
	EXPECT_THROW((void)Quat::FromXYZW({0, 0, 0, 0}), std::invalid_argument);
}

TEST_F(NarrowPhaseTest, SphereSphereAndSphereBoxThresholds)
{
	for (bool box : {false, true})
	{
		const NarrowShapeRef b = box ? NarrowShapeRef{std::cref(mBox)} : NarrowShapeRef{std::cref(mSphere)};
		const double		 boundary = box ? 1.5 : 1;
		for (double gap : {0.25, 0.0, -0.125, -0.75})
		{
			SCOPED_TRACE(box);
			SCOPED_TRACE(gap);
			NarrowPhaseQuery query{{9, std::cref(mSphere), Pose({boundary + gap, 0, 0})}, {2, b}};
			const auto		 result = Check(query, gap > 0 ? 0 : 1);
			if (gap <= 0)
			{
				Near(result.mNormal, Eigen::Vector3d::UnitX());
				EXPECT_DOUBLE_EQ(result.mPoints[0].mSignedGap, gap);
				Near(result.mPoints[0].mPointOnA, {boundary + gap - 0.5, 0, 0});
				Near(result.mPoints[0].mPointOnB, {boundary - 0.5, 0, 0});
			}
			else
				for (double margin : {std::nextafter(gap, 0.0), gap, std::nextafter(gap, 1.0)})
				{
					query.mContactMargin = margin;
					Check(query, margin < gap ? 0 : 1);
				}
		}
	}
}

TEST_F(NarrowPhaseTest, SphereBoxInteriorBoundaryAndCorner)
{
	for (const Vec3 centre : {Vec3{}, Vec3{1, 0, 0}, Vec3{1, 1, 0}, Vec3{1, 1, 1}})
	{
		const auto result = Check({{7, std::cref(mSphere), Pose(centre)}, {0, std::cref(mBox)}}, 1);
		Near(result.mNormal, Eigen::Vector3d::UnitX());
		Near(result.mPoints[0].mPointOnA, {centre.mX - 0.5, centre.mY, centre.mZ});
		Near(result.mPoints[0].mPointOnB, {1, centre.mY, centre.mZ});
		EXPECT_DOUBLE_EQ(result.mPoints[0].mSignedGap, centre.mX - 1.5);
		const FeatureId feature = centre.mZ == 1 ? 26 : centre.mY == 1 ? 18
																	   : 2;
		EXPECT_EQ(result.mPoints[0].mFeatureId & 0xff, feature);
	}
	const auto corner = Check({{7, std::cref(mSphere), Pose({1.25, 1.25, 1.25})}, {0, std::cref(mBox)}}, 1);
	Near(corner.mNormal, Eigen::Vector3d::Ones().normalized());
	Near(corner.mPoints[0].mPointOnB, Eigen::Vector3d::Ones());
	EXPECT_NEAR(corner.mPoints[0].mSignedGap, std::sqrt(3.0) / 4 - 0.5, 1e-12);
}

TEST_F(NarrowPhaseTest, GroundPairsAndMargin)
{
	for (const NarrowShapeRef ground : {NarrowShapeRef{std::cref(mPlane)}, NarrowShapeRef{std::cref(mHalfSpace)}})
		for (bool box : {false, true})
		{
			const NarrowShapeRef a = box ? NarrowShapeRef{std::cref(mBox)} : NarrowShapeRef{std::cref(mSphere)};
			const double		 extent = box ? 1 : 0.5;
			const std::size_t	 count = box ? 4 : 1;
			for (double gap : {0.125, 0.0, -0.125, -5.0})
			{
				SCOPED_TRACE(static_cast<int>(KindOf(ground)));
				SCOPED_TRACE(box);
				SCOPED_TRACE(gap);
				NarrowPhaseQuery query{{7, a, Pose({0, 0, extent + gap})}, {0, ground}};
				Check(query, gap > 0 ? 0 : count);
				if (gap > 0)
				{
					query.mContactMargin = std::nextafter(gap, 0.0);
					Check(query, 0);
				}
				for (double margin : {std::max(gap, 0.0), std::max(gap + 0.5, 0.0)})
				{
					query.mContactMargin = margin;
					const auto result = Check(query, count);
					Near(result.mNormal, Eigen::Vector3d::UnitZ());
					for (std::size_t i = 0; i < result.mCount; ++i)
					{
						const auto &point = result.mPoints[i];
						EXPECT_DOUBLE_EQ(point.mSignedGap, gap);
						EXPECT_DOUBLE_EQ(point.mPointOnA.mZ, gap);
						EXPECT_DOUBLE_EQ(point.mPointOnB.mZ, 0);
						EXPECT_DOUBLE_EQ(point.mPointOnA.mX, point.mPointOnB.mX);
						EXPECT_DOUBLE_EQ(point.mPointOnA.mY, point.mPointOnB.mY);
					}
				}
			}
		}
}

TEST_F(NarrowPhaseTest, NestedRotationsMatchIndependentAnalyticWitnesses)
{
	const Transform			aBody{{0.2, 0.3, 0.5}, Quat::FromAxisAngle({1, 2, -1}, 0.31)};
	const Transform			bBody{{-0.3, 0.1, 0.2}, Quat::FromAxisAngle({0, 1, 2}, -0.42)};
	const Transform			aLocal{{0.2, 0.1, -0.1}, Quat::FromAxisAngle({-1, 0, 1}, 0.5)};
	const Transform			bLocal{{0.1, 0.2, -0.2}, Quat::FromAxisAngle({1, 0, 1}, -0.6)};
	const Eigen::Isometry3d a = EigenPose(aBody) * EigenPose(aLocal);
	const Eigen::Isometry3d b = EigenPose(bBody) * EigenPose(bLocal);
	const Eigen::Vector3d	centre = b.inverse() * a.translation();
	for (NarrowShapeRef shape : {NarrowShapeRef{std::cref(mSphere)}, NarrowShapeRef{std::cref(mHalfSpace)}, NarrowShapeRef{std::cref(mBox)}})
	{
		const auto		result = Check({{10, std::cref(mSphere), aBody, aLocal}, {4, shape, bBody, bLocal}, 2}, 1);
		const auto	   &point = result.mPoints[0];
		Eigen::Vector3d normal, witness;
		switch (KindOf(shape))
		{
		case Kind::Sphere:
			normal = centre.normalized();
			witness = mSphere.GetRadius() * normal;
			break;
		case Kind::HalfSpace:
			normal = Eigen::Vector3d::UnitZ();
			witness = {centre.x(), centre.y(), 0};
			break;
		default:
			ASSERT_LT(centre.cwiseAbs().maxCoeff(), 1);
			Eigen::Index axis;
			centre.cwiseAbs().maxCoeff(&axis);
			normal = Eigen::Vector3d::Zero();
			normal[axis] = centre[axis] < 0 ? -1 : 1;
			witness = centre;
			witness[axis] = normal[axis];
			break;
		}
		const Eigen::Vector3d localSphere = centre - normal * mSphere.GetRadius();
		Near(result.mNormal, b.linear() * normal);
		Near(point.mPointOnA, b * localSphere);
		Near(point.mPointOnB, b * witness);
		EXPECT_NEAR(point.mSignedGap, (localSphere - witness).dot(normal), 1e-12);
	}
}

TEST_F(NarrowPhaseTest, RigidMotionPreservesFeaturesAndAnchors)
{
	const Box		 small{{0.5, 0.6, 0.7}};
	const Transform	 g{{3, -7, 6}, Quat::FromAxisAngle({2, -1, 4}, 0.75)};
	const Transform	 local{{0.1, -0.1, 0.2}, Quat::FromAxisAngle({0, 0, 1}, 0.37)};
	const Transform	 groundLocal{{0.2, 0.3, 0.1}, Quat::FromAxisAngle({1, -1, 2}, 0.2)};
	const std::array queries{
		NarrowPhaseQuery{{2, std::cref(mSphere), Pose({0.5, 0, 0}), local}, {8, std::cref(mSphere), Pose({0.1, 0, 0}), local}},
		NarrowPhaseQuery{{2, std::cref(mSphere), Pose({0.5, 0, 0}), local}, {8, std::cref(mSphere), Pose({0.5, 0, 0}), local}},
		NarrowPhaseQuery{{2, std::cref(mSphere), {}, local}, {8, std::cref(mPlane), {}, groundLocal}},
		NarrowPhaseQuery{{2, std::cref(mSphere), Pose({0.75, 0, 0}), local}, {8, std::cref(mBox), {}, local}},
		NarrowPhaseQuery{{2, std::cref(small), {}, local}, {8, std::cref(mHalfSpace), {}, groundLocal}},
		NarrowPhaseQuery{{2, std::cref(small), Pose({0, 0, 1.5}), local}, {8, std::cref(mBox), {}, local}},
		NarrowPhaseQuery{{2, std::cref(mBox), {}, local}, {8, std::cref(mBox), {}, local}}};
	for (auto query : queries)
	{
		SCOPED_TRACE(static_cast<int>(KindOf(query.mA.mShape)));
		SCOPED_TRACE(static_cast<int>(KindOf(query.mB.mShape)));
		const auto original = Run(query);
		ASSERT_GT(original.mCount, 0U);
		query.mA.mWorldFromBody = g * query.mA.mWorldFromBody;
		query.mB.mWorldFromBody = g * query.mB.mWorldFromBody;
		const auto moved = Check(query, original.mCount);
		ASSERT_EQ(moved.mCount, original.mCount);
		const auto			  rotation = EigenPose(g).linear().eval();
		const Eigen::Vector3d expectedNormal = rotation * EigenPoint(original.mNormal);
		Near(moved.mNormal, expectedNormal, 1e-11);
		const Eigen::Matrix3d originalProjection = Eigen::Matrix3d::Identity() - EigenPoint(original.mNormal) * EigenPoint(original.mNormal).transpose();
		const Eigen::Matrix3d movedProjection = EigenPoint(moved.mTangent1) * EigenPoint(moved.mTangent1).transpose() +
												EigenPoint(moved.mTangent2) * EigenPoint(moved.mTangent2).transpose();
		EXPECT_LE((movedProjection - rotation * originalProjection * rotation.transpose()).norm(), 1e-11);
		for (std::size_t i = 0; i < original.mCount; ++i)
		{
			const auto &a = original.mPoints[i], &b = moved.mPoints[i];
			EXPECT_EQ(a.mFeatureId, b.mFeatureId);
			EXPECT_NEAR(a.mSignedGap, b.mSignedGap, 1e-11);
			Near(b.mPointOnA, EigenPose(g) * EigenPoint(a.mPointOnA), 1e-11);
			Near(b.mPointOnB, EigenPose(g) * EigenPoint(a.mPointOnB), 1e-11);
			Near(b.mLocalAnchorA, EigenPoint(a.mLocalAnchorA), 1e-11);
			Near(b.mLocalAnchorB, EigenPoint(a.mLocalAnchorB), 1e-11);
		}
	}
}

TEST_F(NarrowPhaseTest, SubnormalDirectionsAndOverflow)
{
	const double tiny = std::numeric_limits<double>::denorm_min();
	const auto	 result = Check({{0, std::cref(mSphere)}, {42, std::cref(mSphere), Pose({tiny, tiny, 0})}}, 1);
	Near(result.mNormal, Eigen::Vector3d(-1, -1, 0).normalized());
	const double largest = std::numeric_limits<double>::max();
	EXPECT_THROW((void)Run({{0, std::cref(mSphere), Pose({largest, 0, 0})}, {42, std::cref(mSphere), Pose({-largest, 0, 0})}}), std::overflow_error);
	const Box  wide{{1e300, 1e300, 1e300}};
	const auto big = Run({{0, std::cref(wide)}, {42, std::cref(wide), Pose({0, 0, 1e300})}});
	ASSERT_EQ(big.mCount, 4U);
	EXPECT_DOUBLE_EQ(big.mPoints[0].mSignedGap, -1e300);
}

TEST_F(NarrowPhaseTest, SphereBoxEdgeIsStableUnderRigidMotion)
{
	const Sphere		   sphere{0.25};
	const NarrowPhaseQuery base{{1, std::cref(sphere), Pose({1, 1, 0})}, {2, std::cref(mBox)}};
	const auto			   original = Check(base, 1);
	ASSERT_EQ(original.mCount, 1U);
	Near(original.mNormal, Eigen::Vector3d::UnitX());
	EXPECT_EQ(original.mPoints[0].mFeatureId & 0xff, 18U);

	const auto checkMotion = [&](const Transform &g)
	{
		auto moved = base;
		moved.mA.mWorldFromBody = g * base.mA.mWorldFromBody;
		moved.mB.mWorldFromBody = g * base.mB.mWorldFromBody;
		const auto result = Check(moved, 1);
		ASSERT_EQ(result.mCount, 1U);
		const auto &point = result.mPoints[0];
		Near(result.mNormal, EigenPose(g).linear() * EigenPoint(original.mNormal), 1e-11);
		Near(point.mPointOnA, EigenPose(g) * EigenPoint(original.mPoints[0].mPointOnA), 1e-11);
		Near(point.mPointOnB, EigenPose(g) * EigenPoint(original.mPoints[0].mPointOnB), 1e-11);
		Near(point.mLocalAnchorA, EigenPoint(original.mPoints[0].mLocalAnchorA));
		Near(point.mLocalAnchorB, EigenPoint(original.mPoints[0].mLocalAnchorB));
		EXPECT_EQ(point.mFeatureId, original.mPoints[0].mFeatureId);
		EXPECT_NEAR(point.mSignedGap, original.mPoints[0].mSignedGap, 1e-11);
	};
	for (Vec3 translation : {Vec3{}, Vec3{3, -7, 6}, Vec3{30, -70, 60}, Vec3{300, -700, 600}, Vec3{3000, -7000, 6000}})
	{
		SCOPED_TRACE(EigenPoint(translation).transpose());
		for (int k = 1; k <= 628; ++k)
		{
			SCOPED_TRACE(k);
			checkMotion(Transform{translation, Quat::FromAxisAngle({2, -1, 4}, 0.01 * k)});
		}
	}

	// A one-ULP exterior offset still uses the actual signed gap.
	const double	 offset = std::nextafter(1.0, 2.0) - 1;
	const Sphere	 tiny{offset / 2};
	NarrowPhaseQuery nearEdge{{1, std::cref(tiny), Pose({1 + offset, 1, 0})}, {2, std::cref(mBox)}};
	Check(nearEdge, 0);
	nearEdge.mContactMargin = offset / 2;
	const auto atMargin = Check(nearEdge, 1);
	ASSERT_EQ(atMargin.mCount, 1U);
	EXPECT_EQ(atMargin.mPoints[0].mSignedGap, offset / 2);
}

TEST_F(NarrowPhaseTest, SphereOutsideLargeBoxEdgeUsesEuclideanGap)
{
	constexpr double	  h = 0x1p50;
	const Box			  box{{h, h, 1}};
	const Sphere		  separated{1.25}, overlapping{1.5};
	const Transform		  pose = Pose({h + 1, h + 1, 0});
	const Eigen::Vector3d normal = Eigen::Vector3d(1, 1, 0).normalized();
	const double		  distance = std::sqrt(2.0);
	const double		  gap = distance - separated.GetRadius();
	NarrowPhaseQuery	  query{{1, std::cref(separated), pose}, {2, std::cref(box)}};

	Check(query, 0);
	query.mContactMargin = std::nextafter(gap, 0.0);
	Check(query, 0);

	// A mixed-axis projection also has to pass the closest-point margin.
	const Transform g{{}, Quat::FromAxisAngle({0, 0, 1}, 0x1p-51)};
	auto			rotated = query;
	rotated.mA.mWorldFromBody = g * pose;
	rotated.mB.mWorldFromBody = g;
	rotated.mContactMargin = 0;
	Check(rotated, 0);

	const auto checkExterior = [&](double inGap, double inRadius)
	{
		const auto result = Run(query);
		const auto reverse = Run({query.mB, query.mA, query.mContactMargin});
		ASSERT_EQ(result.mCount, 1U);
		ASSERT_EQ(reverse.mCount, 1U);
		Near(result.mNormal, normal);
		Near(reverse.mNormal, -normal);
		const auto &a = result.mPoints[0], &b = reverse.mPoints[0];
		EXPECT_DOUBLE_EQ(a.mSignedGap, inGap);
		EXPECT_EQ(b.mSignedGap, a.mSignedGap);
		EXPECT_EQ(a.mFeatureId & 0xff, 18U);
		EXPECT_EQ(b.mFeatureId, a.mFeatureId);
		// At this scale, the world point rounds to a coarser grid than the sphere's local witness.
		Near(a.mLocalAnchorA, -inRadius * normal);
		Near(a.mPointOnB, {h, h, 0});
		Near(b.mPointOnA, EigenPoint(a.mPointOnB));
		Near(b.mPointOnB, EigenPoint(a.mPointOnA));
	};
	for (double margin : {gap, std::nextafter(gap, std::numeric_limits<double>::infinity())})
	{
		SCOPED_TRACE(margin);
		query.mContactMargin = margin;
		checkExterior(gap, separated.GetRadius());
	}

	query.mA.mShape = std::cref(overlapping);
	query.mContactMargin = 0;
	checkExterior(distance - overlapping.GetRadius(), overlapping.GetRadius());
}

TEST_F(NarrowPhaseTest, SphereBoxEdgeUsesPrecisionOfBodyOriginsAndShapeOffsets)
{
	const Sphere sphere{0.5};
	// At the binade boundary the rounded body displacement exceeds 1 m on
	// both axes. The common shape offset places the composed centres near zero.
	const double	below = std::nextafter(128.0, 0.0);
	const Transform shift = Pose({-128, -128, 0});
	const auto		edge = Check({{1, std::cref(sphere), Pose({below + 1, below + 1, 0}), shift},
								  {2, std::cref(mBox), Pose({below, below, 0}), shift}},
								 1);
	ASSERT_EQ(edge.mCount, 1U);
	Near(edge.mNormal, Eigen::Vector3d::UnitX());
	EXPECT_EQ(edge.mPoints[0].mFeatureId & 0xff, 18U);

	// A common origin or identical rotated offset cancels in CentreDelta.
	// Its ULP cannot hide a resolvable quarter-metre displacement on each axis.
	const Transform far = Pose({0x1p60, 0x1p60, 0});
	const Transform outside = Pose({1.25, 1.25, 0});
	for (const auto &query : {NarrowPhaseQuery{{1, std::cref(sphere), far, outside}, {2, std::cref(mBox), far}},
							  NarrowPhaseQuery{{1, std::cref(sphere), outside, far}, {2, std::cref(mBox), {}, far}}})
	{
		const auto forward = Run(query), reverse = Run({query.mB, query.mA});
		ASSERT_EQ(forward.mCount, 1U);
		ASSERT_EQ(reverse.mCount, 1U);
		const Eigen::Vector3d normal = Eigen::Vector3d(1, 1, 0).normalized();
		Near(forward.mNormal, normal);
		Near(reverse.mNormal, -normal);
		EXPECT_DOUBLE_EQ(forward.mPoints[0].mSignedGap, std::sqrt(2.0) * 0.25 - sphere.GetRadius());
		EXPECT_EQ(reverse.mPoints[0].mSignedGap, forward.mPoints[0].mSignedGap);
		EXPECT_EQ(forward.mPoints[0].mFeatureId, edge.mPoints[0].mFeatureId);
		EXPECT_EQ(reverse.mPoints[0].mFeatureId, edge.mPoints[0].mFeatureId);
	}
}

TEST_F(NarrowPhaseTest, SphereBoxFacePreservesCancellingWorldComponents)
{
	const Sphere		   sphere{0.25};
	const NarrowPhaseShape directSphere{1, std::cref(sphere), Pose({0, 1, 0})};
	const NarrowPhaseShape directBox{2, std::cref(mBox)};
	const auto			   direct = Check({directSphere, directBox}, 1);
	ASSERT_EQ(direct.mCount, 1U);
	Near(direct.mNormal, Eigen::Vector3d::UnitY());
	EXPECT_EQ(direct.mPoints[0].mSignedGap, -0.25);
	EXPECT_EQ(direct.mPoints[0].mFeatureId & 0xff, 4U);

	constexpr double	   h = 0x1p54;
	const Transform		   shift = Pose({-h, 0, 0});
	const NarrowPhaseShape box{2, std::cref(mBox), Pose({h, 0, 0}), shift};
	// The metre along Y comes from the body origin or from the rotated shape offset.
	// In the latter case the half turn maps the sphere's local +H to world -H.
	for (const auto &placedSphere : {directSphere, NarrowPhaseShape{1, std::cref(sphere), Pose({h, 1, 0}), shift},
									 NarrowPhaseShape{1, std::cref(sphere), {{h, 0, 0}, Quat::FromXYZW({0, 1, 0, 0})}, Pose({h, 1, 0})}})
		for (const auto &placedBox : {box, directBox})
		{
			SCOPED_TRACE(EigenPoint(placedSphere.mWorldFromBody.GetPosition()).transpose());
			SCOPED_TRACE(placedBox.mWorldFromBody.GetPosition().mX);
			const auto placed = Check({placedSphere, placedBox}, 1);
			ASSERT_EQ(placed.mCount, 1U);
			Near(placed.mNormal, EigenPoint(direct.mNormal));
			EXPECT_EQ(placed.mPoints[0].mSignedGap, direct.mPoints[0].mSignedGap);
			EXPECT_EQ(placed.mPoints[0].mFeatureId, direct.mPoints[0].mFeatureId);
			Near(placed.mPoints[0].mPointOnA, EigenPoint(direct.mPoints[0].mPointOnA));
			Near(placed.mPoints[0].mPointOnB, EigenPoint(direct.mPoints[0].mPointOnB));
		}
}

TEST_F(NarrowPhaseTest, SphereBoxFaceUsesTheSumOfAllTranslationTerms)
{
	constexpr double	   h = 0x1p54;
	const Sphere		   sphere{0.25};
	const NarrowPhaseShape splitSphere{1, std::cref(sphere), Pose({h, 1, 0}), Pose({-h + 4, 0, 0})};
	const NarrowPhaseShape directSphere{1, std::cref(sphere), Pose({4, 1, 0})};
	for (double x : {0.0, 0x1p-30, 1.0 - 0x1p-30})
	{
		SCOPED_TRACE(x);
		const NarrowPhaseShape directBox{2, std::cref(mBox), Pose({4 - x, 0, 0})};
		const auto			   direct = Check({directSphere, directBox}, 1);
		ASSERT_EQ(direct.mCount, 1U);
		Near(direct.mNormal, Eigen::Vector3d::UnitY());
		EXPECT_EQ(direct.mPoints[0].mSignedGap, -0.25);
		EXPECT_EQ(direct.mPoints[0].mFeatureId & 0xff, 4U);
		// H + (-H + 4) - (4 - x), or H + (-H + 4) - 6 - (-2 - x).
		// Both expansions sum to x without a pair of opposite nonzero terms.
		for (const auto &box : {directBox, NarrowPhaseShape{2, std::cref(mBox), Pose({6, 0, 0}), Pose({-2 - x, 0, 0})}})
		{
			SCOPED_TRACE(box.mWorldFromBody.GetPosition().mX);
			const auto placed = Check({splitSphere, box}, 1);
			ASSERT_EQ(placed.mCount, 1U);
			Near(placed.mNormal, EigenPoint(direct.mNormal));
			EXPECT_EQ(placed.mPoints[0].mSignedGap, direct.mPoints[0].mSignedGap);
			EXPECT_EQ(placed.mPoints[0].mFeatureId, direct.mPoints[0].mFeatureId);
			Near(placed.mPoints[0].mPointOnA, EigenPoint(direct.mPoints[0].mPointOnA));
			Near(placed.mPoints[0].mPointOnB, EigenPoint(direct.mPoints[0].mPointOnB));
		}
	}
}

TEST_F(NarrowPhaseTest, CoarseWorldCoordinatesPreserveResolvedRotatedBoxFace)
{
	constexpr double h = 0x1p54;
	const Sphere	 sphere{0.25};
	const Box		 box{{1, 16, 1}};
	const Quat		 rotation = Quat::FromAxisAngle({0, 0, 1}, 0.7);
	for (double x : {0.0, 1.0 - 0x1p-30})
	{
		SCOPED_TRACE(x);
		const Vec3 centre = rotation.Rotate({x, 16, 0});
		const auto reference = Check({{1, std::cref(sphere), Pose(centre)}, {2, std::cref(box), {{}, rotation}}}, 1);
		ASSERT_EQ(reference.mCount, 1U);
		EXPECT_EQ(reference.mPoints[0].mFeatureId & 0xff, 4U);
		// At H the world grid is coarser than the entire width of the box.
		// The relative displacement is still available from the four terms.
		const NarrowPhaseQuery far{{1, std::cref(sphere), Pose({h + 4, h, 0}), Pose(centre - Vec3{4, 0, 0})},
								   {2, std::cref(box), {{h, h, 0}, rotation}}};
		for (bool swapped : {false, true})
		{
			const auto placed = Run(swapped ? NarrowPhaseQuery{far.mB, far.mA} : far);
			ASSERT_EQ(placed.mCount, 1U);
			Near(placed.mNormal, EigenPoint(swapped ? -reference.mNormal : reference.mNormal));
			const auto &point = placed.mPoints[0];
			EXPECT_NEAR(point.mSignedGap, reference.mPoints[0].mSignedGap, 1e-12);
			EXPECT_EQ(point.mFeatureId, reference.mPoints[0].mFeatureId);
			Near(swapped ? point.mLocalAnchorA : point.mLocalAnchorB, {x, 16, 0});
		}
	}
}

TEST_F(NarrowPhaseTest, RotatedSphereOutsideLargeBoxEdgeKeepsEuclideanPenetration)
{
	constexpr double	  h = 0x1p50;
	const Box			  box{{h, h, 1}};
	const Sphere		  sphere{1.5};
	const Eigen::Vector3d diagonal = Eigen::Vector3d(1, 1, 0).normalized();
	const Transform		  g{{}, Quat::FromAxisAngle({0, 0, 1}, 0x1p-51)};
	for (double offset : {1.0, 0.25})
	{
		SCOPED_TRACE(offset);
		const NarrowPhaseQuery base{{1, std::cref(sphere), Pose({h + offset, h + offset, 0})}, {2, std::cref(box)}};
		const auto			   original = Run(base);
		ASSERT_EQ(original.mCount, 1U);
		const double gap = std::sqrt(2.0) * offset - sphere.GetRadius();
		EXPECT_DOUBLE_EQ(original.mPoints[0].mSignedGap, gap);
		Near(original.mNormal, diagonal);

		// The same displacement assembled exactly from two nonzero terms
		// must not acquire another half ULP at the scale of the large box.
		const NarrowPhaseQuery split{{1, std::cref(sphere), Pose({h, h, 0}), Pose({offset, offset, 0})}, base.mB};
		for (bool swapped : {false, true})
		{
			const auto result = Run(swapped ? NarrowPhaseQuery{split.mB, split.mA} : split);
			ASSERT_EQ(result.mCount, 1U);
			EXPECT_DOUBLE_EQ(result.mPoints[0].mSignedGap, gap);
			EXPECT_EQ(result.mPoints[0].mFeatureId, original.mPoints[0].mFeatureId);
			Near(result.mNormal, swapped ? -diagonal : diagonal);
		}

		auto rotated = base;
		rotated.mA.mWorldFromBody = g * base.mA.mWorldFromBody;
		rotated.mB.mWorldFromBody = g;
		const auto forward = Run(rotated);
		const auto reverse = Run({rotated.mB, rotated.mA});
		ASSERT_EQ(forward.mCount, 1U);
		ASSERT_EQ(reverse.mCount, 1U);
		const Eigen::Vector3d normal = EigenPose(g).linear() * diagonal;
		Near(forward.mNormal, normal);
		Near(reverse.mNormal, -normal);

		const auto &point = forward.mPoints[0], &swapped = reverse.mPoints[0];
		EXPECT_DOUBLE_EQ(point.mSignedGap, gap);
		EXPECT_EQ(swapped.mSignedGap, point.mSignedGap);
		EXPECT_EQ(point.mFeatureId & 0xff, 18U);
		EXPECT_EQ(point.mFeatureId, original.mPoints[0].mFeatureId);
		EXPECT_EQ(swapped.mFeatureId, point.mFeatureId);
		Near(point.mLocalAnchorA, -sphere.GetRadius() * diagonal);
		Near(point.mLocalAnchorB, {h, h, 0});
		Near(swapped.mLocalAnchorA, EigenPoint(point.mLocalAnchorB));
		Near(swapped.mLocalAnchorB, EigenPoint(point.mLocalAnchorA));
		Near(swapped.mPointOnA, EigenPoint(point.mPointOnB));
		Near(swapped.mPointOnB, EigenPoint(point.mPointOnA));
	}
}

TEST_F(NarrowPhaseTest, BodyAndShapeOffsetCancellationPreservesSeparation)
{
	const Sphere		   sphere{0.25};
	const NarrowPhaseQuery query{{1, std::cref(sphere), Pose({0x1p54, 0, 0}), Pose({-0x1p54, 0, 0})},
								 {2, std::cref(sphere), Pose({1, 0, 0})}};
	Check(query, 0);
}

TEST_F(NarrowPhaseTest, ShapeOffsetsRetainGapsAtLargeWorldOrigins)
{
	const Transform	 origin{{1e100, 0, 0}, {}};
	NarrowPhaseQuery query{{0, std::cref(mSphere), origin, Pose({0.5, 0, 0})},
						   {42, std::cref(mSphere), origin, Pose({-0.5, 0, 0})}};
	const auto		 result = Run(query);
	ASSERT_EQ(result.mCount, 1U);
	EXPECT_EQ(result.mPoints[0].mSignedGap, 0);
	EXPECT_EQ(result.mNormal.mX, 1);
	query.mA.mBodyFromShape = Pose({0.75, 0, 0});
	EXPECT_EQ(Run(query).mCount, 0U);

	const Sphere	wide{1.3e308};
	const Transform far{{-1.1e308, -1.1e308, -1.1e308}, {}};
	const auto		scaled = Run({{0, std::cref(wide)}, {42, std::cref(wide), far}});
	ASSERT_EQ(scaled.mCount, 1U);
	EXPECT_NEAR(scaled.mPoints[0].mSignedGap / 1e308, std::sqrt(3.0) * 1.1 - 2.6, 1e-12);
}
} // namespace
