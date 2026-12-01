#include <HibikiPhysics/AnalyticShapes.h>
#include <HibikiPhysics/Math.h>
#include <Eigen/Geometry>
#include <gtest/gtest.h>
#include <cmath>
#include <format>
#include <limits>
#include <numbers>
#include <random>
#include <stdexcept>

namespace
{
using namespace HibikiPhysics;
constexpr double Tolerance = 1e-12;
constexpr double QuarterTurn = std::numbers::pi_v<double> / 2;

void ExpectVector(Vec3 actual, const Eigen::Vector3d &expected)
{
	EXPECT_NEAR(actual.mX, expected.x(), Tolerance);
	EXPECT_NEAR(actual.mY, expected.y(), Tolerance);
	EXPECT_NEAR(actual.mZ, expected.z(), Tolerance);
}

TEST(RigidMath, VectorAlgebraAndIdentity)
{
	const Vec3			  a{1, 2, -3}, b{-2, 4, 1};
	const Eigen::Vector3d ea(1, 2, -3), eb(-2, 4, 1);
	ExpectVector(a + b, ea + eb);
	ExpectVector(a - b, ea - eb);
	ExpectVector(-a, -ea);
	ExpectVector(2.5 * a, 2.5 * ea);
	ExpectVector(a * 2.5, ea * 2.5);
	ExpectVector(a.Cross(b), ea.cross(eb));
	EXPECT_DOUBLE_EQ(a.Dot(b), ea.dot(eb));
	EXPECT_NEAR(a.Length(), ea.norm(), Tolerance);
	EXPECT_EQ(Quat{}.ToXYZW(), (std::array{0., 0., 0., 1.}));
	ExpectVector(Transform{}.TransformPoint(a), ea);
	ExpectVector(Quat{}.Rotate(a), ea);
}

TEST(RigidMath, ComponentOrderAndScaledInputs)
{
	const Eigen::Quaterniond reference(Eigen::AngleAxisd(QuarterTurn, Eigen::Vector3d::UnitZ()));
	const Vec3				 v{2, -1, 3};
	const Eigen::Vector3d	 expected = reference * Eigen::Vector3d(2, -1, 3);
	for (double scale : {2., -2., std::numeric_limits<double>::max(), std::numeric_limits<double>::denorm_min()})
	{
		const auto q = Quat::FromXYZW({0, 0, scale, scale});
		ExpectVector(q.Rotate(v), expected);
		ExpectVector(Quat::FromWXYZ({scale, 0, 0, scale}).Rotate(v), expected);
		const auto xyzw = q.ToXYZW();
		EXPECT_NEAR(Eigen::Map<const Eigen::Vector4d>(xyzw.data()).norm(), 1., Tolerance);
	}
	const std::array		 xyzw{1., 2., 3., 4.};
	const auto				 q = Quat::FromXYZW(xyzw);
	const Eigen::Quaterniond eq = Eigen::Quaterniond(4, 1, 2, 3).normalized();
	const auto				 outgoing = q.ToWXYZ();
	EXPECT_NEAR(outgoing[0], eq.w(), Tolerance);
	EXPECT_NEAR(outgoing[1], eq.x(), Tolerance);
	EXPECT_NEAR(outgoing[2], eq.y(), Tolerance);
	EXPECT_NEAR(outgoing[3], eq.z(), Tolerance);
	ExpectVector(Quat::FromWXYZ(outgoing).Rotate(v), eq * Eigen::Vector3d(2, -1, 3));
}

TEST(RigidMath, BoxRotationTranslationAndInverse)
{
	const Box				box({1, 0.5, 0.2});
	const auto				half = box.GetHalfExtents();
	const Vec3				face{half[0], 0, 0}, localX{1, 0, 0};
	const auto				rotation = Quat::FromAxisAngle({0, 0, 7}, QuarterTurn);
	const Transform			pose({3, 2, 0}, rotation);
	const Eigen::Isometry3d reference(Eigen::Translation3d(3, 2, 0) * Eigen::AngleAxisd(QuarterTurn, Eigen::Vector3d::UnitZ()));
	const auto				point = pose.TransformPoint(face);
	ExpectVector(point, {3, 3, 0});
	ExpectVector(point, reference * Eigen::Vector3d(half[0], 0, 0));
	ExpectVector(pose.TransformDirection(localX), reference.linear() * Eigen::Vector3d::UnitX());
	ExpectVector(pose.Inverse().TransformPoint(point), {1, 0, 0});
	ExpectVector(pose.Inverse().TransformPoint({2, 5, 7}), reference.inverse() * Eigen::Vector3d(2, 5, 7));
	ExpectVector(rotation.Inverse().Rotate({0, 1, 0}), {1, 0, 0});

	const Transform turn({}, rotation), shift({3, 2, 0}, {});
	ExpectVector((shift * turn).TransformPoint(face), {3, 3, 0});
	ExpectVector((turn * shift).TransformPoint(face), {-2, 4, 0});
}

TEST(RigidMath, ParentChildComposition)
{
	const Transform			parent({3, 2, 0}, Quat::FromAxisAngle({0, 0, 1}, QuarterTurn));
	const Transform			child({0.5, -1, 2}, Quat::FromAxisAngle({1, 2, 0}, -0.73));
	const Eigen::Isometry3d ep(Eigen::Translation3d(3, 2, 0) * Eigen::AngleAxisd(QuarterTurn, Eigen::Vector3d::UnitZ()));
	const Eigen::Isometry3d ec(Eigen::Translation3d(0.5, -1, 2) * Eigen::AngleAxisd(-0.73, Eigen::Vector3d(1, 2, 0).normalized()));
	const Eigen::Isometry3d expected = ep * ec;
	const Transform			world = parent * child;
	ExpectVector(world.GetPosition(), expected.translation());
	for (double x : {-1., 1.})
		for (double y : {-0.5, 0.5})
			for (double z : {-0.2, 0.2})
			{
				const Vec3			  corner{x, y, z};
				const Eigen::Vector3d e(x, y, z);
				ExpectVector(world.TransformPoint(corner), expected * e);
				ExpectVector(parent.TransformPoint(child.TransformPoint(corner)), expected * e);
				ExpectVector(world.TransformDirection(corner), expected.linear() * e);
				ExpectVector(world.Inverse().TransformPoint(world.TransformPoint(corner)), e);
			}
}

TEST(RigidMath, RepeatedCompositionMaintainsUnitRotation)
{
	const auto step = Quat::FromAxisAngle({1, 2, 3}, 0.001);
	Quat	   total;
	for (int i = 0; i < 1000; ++i)
		total = total * step;
	const auto components = total.ToXYZW();
	EXPECT_NEAR(Eigen::Map<const Eigen::Vector4d>(components.data()).norm(), 1., Tolerance);
	ExpectVector(total.Rotate({1, 0, 0}), Eigen::AngleAxisd(1., Eigen::Vector3d(1, 2, 3).normalized()) * Eigen::Vector3d::UnitX());
}

TEST(RigidMath, RejectsInvalidRotationsAndPositions)
{
	EXPECT_THROW((void)Quat::FromXYZW({}), std::invalid_argument);
	EXPECT_THROW((void)Quat::FromAxisAngle({}, 1), std::invalid_argument);
	for (double bad : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
	{
		for (std::size_t i = 0; i < 4; ++i)
		{
			std::array components{1., 2., 3., 4.};
			components[i] = bad;
			EXPECT_THROW((void)Quat::FromXYZW(components), std::invalid_argument);
		}
		EXPECT_THROW((void)Quat::FromAxisAngle({1, bad, 0}, 1), std::invalid_argument);
		EXPECT_THROW((void)Quat::FromAxisAngle({1, 0, 0}, bad), std::invalid_argument);
		EXPECT_THROW((void)Transform({bad, 0, 0}, {}), std::invalid_argument);
	}
}

Eigen::Matrix3d ToEigen(const Mat3 &matrix)
{
	return Eigen::Map<const Eigen::Matrix<double, 3, 3, Eigen::RowMajor>>(matrix.mElements.data());
}

TEST(RigidMath, MatrixAlgebraAndSkewMatchEigen)
{
	const Mat3			  a = Mat3::FromColumns({1, 6, 4}, {-2, 0.3, 1}, {-5, 2, 0.5});
	const Mat3			  b = Mat3::FromColumns({-1, 4, 0.6}, {0, 7, -2}, {1, 2, -3});
	const Eigen::Matrix3d ea = ToEigen(a), eb = ToEigen(b);
	const auto			  expect = [](const Mat3 &actual, const Eigen::Matrix3d &expected)
	{
		EXPECT_LE((ToEigen(actual) - expected).cwiseAbs().maxCoeff(), Tolerance);
	};
	expect({}, Eigen::Matrix3d::Zero());
	expect(Mat3::Identity(), Eigen::Matrix3d::Identity());
	expect(Mat3::Diagonal({2, 3, -4}), Eigen::Vector3d(2, 3, -4).asDiagonal());
	expect(a + b, ea + eb);
	expect(a - b, ea - eb);
	expect(a * b, ea * eb);
	expect(b * a, eb * ea);
	expect(a.Transpose(), ea.transpose());
	expect(2.5 * a, ea * 2.5);
	EXPECT_NEAR(a.Trace(), ea.trace(), Tolerance);
	EXPECT_NEAR(a.Determinant(), ea.determinant(), Tolerance);
	const Vec3			  v{0.8, -1.5, 0.7}, w{2, -1, 6};
	const Eigen::Vector3d ev(v.mX, v.mY, v.mZ), ew(w.mX, w.mY, w.mZ);
	ExpectVector(a * v, ea * ev);
	ExpectVector(Skew(v) * w, ev.cross(ew));
}

TEST(RigidMath, SO3MapsMatchEigenIncludingSmallAnglesAndHalfTurns)
{
	constexpr double					   pi = std::numbers::pi;
	std::mt19937						   random(73);
	std::uniform_real_distribution<double> coordinate(-1, 1);
	double								   matrixError = 0, vectorError = 0;
	for (int sample = 0; sample < 24; ++sample)
	{
		const Eigen::Vector3d axis = Eigen::Vector3d(coordinate(random), coordinate(random), coordinate(random)).normalized();
		for (double angle : {0., 1e-12, 0.999e-4, 1.001e-4, 0.2, 1.7, pi - 1e-9, pi, pi + 1e-9})
		{
			const Vec3				 vector{angle * axis.x(), angle * axis.y(), angle * axis.z()};
			const Mat3				 rotation = Exp(vector);
			const Eigen::Quaterniond expected(Eigen::AngleAxisd(angle, axis));
			const Eigen::Matrix3d	 matrix = expected.toRotationMatrix();
			const auto				 q = Quat::FromWXYZ({expected.w(), expected.x(), expected.y(), expected.z()});
			const auto				 neg = Quat::FromWXYZ({-expected.w(), -expected.x(), -expected.y(), -expected.z()});
			for (const Mat3 &actual : {rotation, ToMat3(q), ToMat3(neg), ToMat3(ToQuat(rotation)), Exp(Log(rotation))})
				matrixError = std::max(matrixError, (ToEigen(actual) - matrix).cwiseAbs().maxCoeff());
			const auto logged = Log(rotation);
			EXPECT_LE(logged.Length(), pi + Tolerance);
			if (angle < pi - 1e-8)
				vectorError = std::max(vectorError, (Eigen::Vector3d(logged.mX, logged.mY, logged.mZ) - angle * axis).norm());
		}
	}
	EXPECT_LE(matrixError, Tolerance);
	EXPECT_LE(vectorError, Tolerance);
	RecordProperty("max_matrix_error", std::format("{:.15g}", matrixError));
	RecordProperty("max_log_vector_error", std::format("{:.15g}", vectorError));
	EXPECT_EQ(Exp({}).mElements, Mat3::Identity().mElements);
	ExpectVector(Log(Mat3::Diagonal({-1, 1, -1})), {0, pi, 0});
	const auto qx = Quat::FromAxisAngle({1, 0, 0}, 0.8), qy = Quat::FromAxisAngle({0, 1, 0}, -0.6);
	EXPECT_LE((ToEigen(ToMat3(qx * qy)) - ToEigen(ToMat3(qx)) * ToEigen(ToMat3(qy))).cwiseAbs().maxCoeff(), Tolerance);
}

TEST(RigidMath, RejectsImproperAndNonFiniteSO3Inputs)
{
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const double inf = std::numeric_limits<double>::infinity();
	const double max = std::numeric_limits<double>::max();
	for (const Mat3 &bad : {Mat3{}, Mat3::Diagonal({-1, 1, 1}), Mat3::Diagonal({1.0001, 1, 1}), Mat3::Diagonal({nan, 1, 1}), Mat3::Diagonal({max, max, max})})
	{
		EXPECT_THROW((void)ToQuat(bad), std::invalid_argument);
		EXPECT_THROW((void)Log(bad), std::invalid_argument);
	}
	for (Vec3 vector : {Vec3{nan, 0, 0}, Vec3{inf, 0, 0}, Vec3{max, max, 0}})
		EXPECT_THROW((void)Exp(vector), std::invalid_argument);
}
} // namespace
