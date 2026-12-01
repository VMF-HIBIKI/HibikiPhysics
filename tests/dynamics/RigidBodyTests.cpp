#include <HibikiPhysics/FreeRigidStep.h>
#include <Eigen/Geometry>
#include <gtest/gtest.h>
#include <format>
#include <limits>
#include <stdexcept>

namespace
{
using namespace HibikiPhysics;

Eigen::Matrix3d ToEigen(const Mat3 &matrix)
{
	return Eigen::Map<const Eigen::Matrix<double, 3, 3, Eigen::RowMajor>>(matrix.mElements.data());
}

double Error(const Mat3 &actual, const Eigen::Matrix3d &expected)
{
	return (ToEigen(actual) - expected).cwiseAbs().maxCoeff();
}

TEST(RigidBodyProperties, CuboidAndRotatedInertiaRoundTrip)
{
	const Eigen::Vector3d	  half(1, 0.65, 0.35);
	const Eigen::Matrix3d	  j = half.cwiseAbs2().asDiagonal();
	const Eigen::Matrix3d	  i = j.trace() * Eigen::Matrix3d::Identity() - j;
	const Mat3				  inertia = Mat3::Diagonal({0.545, 1.1225, 1.4225});
	const Vec3				  center{0.2, 2, -1};
	const RigidBodyProperties body(3, center, inertia);
	EXPECT_DOUBLE_EQ(body.GetMass(), 3);
	EXPECT_EQ((body.GetLocalCenterOfMass() - center).Length(), 0);
	const auto			  turn = Quat::FromAxisAngle({1, 2, -1}, 0.4);
	const auto			  r = ToMat3(turn);
	const Eigen::Matrix3d rotation = Eigen::AngleAxisd(0.4, Eigen::Vector3d(1, 2, -1).normalized()).toRotationMatrix();
	const Mat3			  rotated = r * inertia * r.Transpose();
	const Mat3			  moment = MassSecondMomentFromInertia(rotated);
	const Mat3			  recovered = InertiaFromMassSecondMoment(moment);
	const double		  error = std::max({Error(body.GetInertiaAboutComBody(), i), Error(body.GetMassSecondMoment(), j),
											Error(moment, rotation * j * rotation.transpose()), Error(recovered, ToEigen(rotated)),
											Error(MassSecondMomentFromInertia(recovered), ToEigen(moment))});
	EXPECT_LE(error, 1e-12);
	RecordProperty("inertia_max_error", std::format("{:.15g}", error));
}

TEST(RigidBodyProperties, ValidatesSymmetryAndDynamicDomainAtEachScale)
{
	const Mat3	 identity = Mat3::Identity();
	const double nan = std::numeric_limits<double>::quiet_NaN();
	for (double mass : {0., -1., nan, std::numeric_limits<double>::infinity()})
		EXPECT_THROW((void)RigidBodyProperties(mass, {}, identity), std::invalid_argument);
	EXPECT_THROW((void)RigidBodyProperties(1, {nan, 0, 0}, identity), std::invalid_argument);
	Mat3 asymmetric = identity;
	asymmetric(1, 2) = 1e-8;
	for (const Mat3 &bad : {asymmetric, Mat3::Diagonal({-1, 1, 1}), Mat3::Diagonal({0, 1, 1}), Mat3::Diagonal({1, 1, 2.01}), Mat3::Diagonal({nan, 1, 1})})
		EXPECT_THROW((void)MassSecondMomentFromInertia(bad), std::invalid_argument);
	EXPECT_THROW((void)InertiaFromMassSecondMoment(Mat3::Diagonal({1, 0, 0})), std::invalid_argument);
	EXPECT_THROW((void)InertiaFromMassSecondMoment(Mat3::Diagonal({1, 1, -1e-8})), std::invalid_argument);

	const Mat3 plane = Mat3::Diagonal({1, 2, 0});
	EXPECT_EQ(InertiaFromMassSecondMoment(plane).mElements, (Mat3::Diagonal({2, 1, 3}).mElements));
	const Mat3 repaired = MassSecondMomentFromInertia(Mat3::Diagonal({2, 1, 3 + 1e-14}));
	EXPECT_EQ(repaired(2, 2), 0);
	const Mat3 turn = Exp({0.7, -0.4, 0.2});
	const Mat3 nearPlane = turn * Mat3::Diagonal({1, 2, -1e-14}) * turn.Transpose();
	EXPECT_LE(Error(MassSecondMomentFromInertia(InertiaFromMassSecondMoment(nearPlane)), ToEigen(turn * plane * turn.Transpose())), 1e-12);
	EXPECT_THROW((void)InertiaFromMassSecondMoment(turn * Mat3::Diagonal({1, 2, -1e-7}) * turn.Transpose()), std::invalid_argument);

	const double min = std::numeric_limits<double>::denorm_min();
	EXPECT_THROW((void)MassSecondMomentFromInertia(min * identity), std::invalid_argument);
	EXPECT_EQ(MassSecondMomentFromInertia((2 * min) * identity).mElements, (min * identity).mElements);
	for (double scale : {1e-210, 1e210})
		EXPECT_LE(Error((1 / scale) * MassSecondMomentFromInertia(scale * identity), 0.5 * Eigen::Matrix3d::Identity()), 1e-12);
	const Mat3 slender = Mat3::Diagonal({1e-100, 1, 1});
	const Mat3 slenderMoment = MassSecondMomentFromInertia(slender);
	EXPECT_DOUBLE_EQ(slenderMoment(1, 1), 5e-101);
	EXPECT_DOUBLE_EQ(slenderMoment(2, 2), 5e-101);
	EXPECT_EQ(InertiaFromMassSecondMoment(slenderMoment).mElements, slender.mElements);
	EXPECT_THROW((void)InertiaFromMassSecondMoment(std::numeric_limits<double>::max() * identity), std::invalid_argument);
}

TEST(RigidBodyProperties, ResolvesNegativeEigenvalueInNearZeroSubspace)
{
	Mat3 input = Mat3::Diagonal({2e-18, 1, 1});
	input(1, 2) = input(2, 1) = -5e-16;
	const RigidBodyProperties properties(1, {}, input);
	const Mat3				  moment = MassSecondMomentFromInertia(input);
	EXPECT_EQ(moment.mElements, properties.GetMassSecondMoment().mElements);

	const Vec3	 negativeDirection{0, 1, -1};
	const double projectedQuadratic = negativeDirection.Dot(moment * negativeDirection);
	EXPECT_GE(projectedQuadratic, 0);
	EXPECT_GE(moment(1, 1) * moment(2, 2) - moment(1, 2) * moment(2, 1), 0);
	EXPECT_NEAR(moment(1, 1), (5e-16 + 1e-18) / 2, 1e-30);
	EXPECT_NEAR(moment(2, 2), moment(1, 1), 1e-30);
	EXPECT_NEAR(moment(1, 2), moment(1, 1), 1e-30);
	RecordProperty("projected_quadratic", std::format("{:.15g}", projectedQuadratic));

	const Mat3 inertia = InertiaFromMassSecondMoment(moment);
	EXPECT_EQ(inertia.mElements, properties.GetInertiaAboutComBody().mElements);
	EXPECT_NEAR(inertia(0, 0), 5e-16 + 1e-18, 1e-30);
	EXPECT_GT(inertia(0, 0), 0);
	EXPECT_GT(inertia(1, 1), 0);
	EXPECT_GT(inertia(1, 1) * inertia(2, 2) - inertia(1, 2) * inertia(2, 1), 0);
}

TEST(RigidBodyState, InitializesComPoseAndWorldVelocities)
{
	const auto rotation = Quat::FromAxisAngle({1, 2, -1}, 0.6);
	const Vec3 origin{1, 2, 3}, localCenter{-1, 0.8, 0.2}, velocity{0.2, -0.4, 1}, angular{1.1, 2.1, -3.1};
	const auto state = RigidBodyState::FromWorldKinematics({origin + rotation.Rotate(localCenter), rotation}, velocity, angular);
	EXPECT_LE((state.GetComPose().GetPosition() - rotation.Rotate(localCenter) - origin).Length(), 1e-12);
	EXPECT_EQ((state.GetLinearVelocityWorld() - velocity).Length(), 0);
	EXPECT_LE((state.GetAngularVelocityWorld() - angular).Length(), 1e-12);
	EXPECT_LE((state.GetAngularVelocityBody() - rotation.Inverse().Rotate(angular)).Length(), 1e-12);
	const double inf = std::numeric_limits<double>::infinity();
	EXPECT_THROW((void)RigidBodyState::FromWorldKinematics({}, {0, inf, 0}, {}), std::invalid_argument);
	EXPECT_THROW((void)RigidBodyState::FromWorldKinematics({}, {}, {0, 0, inf}), std::invalid_argument);
}

TEST(FreeRigidPotential, RejectsInvalidLoadsStepAndTrial)
{
	const RigidBodyProperties body(1, {}, Mat3::Identity());
	const auto				  state = RigidBodyState::FromWorldKinematics({}, {}, {});
	const double			  nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
	for (double h : {0., -1., inf, nan})
		EXPECT_THROW((void)FreeRigidPotential::Prepare(body, state, {}, h), std::invalid_argument);
	for (auto bad : {RigidStepLoads{{inf, 0, 0}, {}, {}}, RigidStepLoads{{}, {0, nan, 0}, {}}, RigidStepLoads{{}, {}, {0, 0, inf}}})
		EXPECT_THROW((void)FreeRigidPotential::Prepare(body, state, bad, 1), std::invalid_argument);
	const auto prepared = FreeRigidPotential::Prepare(body, state, {}, 1);
	ASSERT_EQ(prepared.mStatus, RigidStepStatus::Converged);
	ASSERT_TRUE(prepared.mPotential);
	EXPECT_THROW((void)prepared.mPotential->Evaluate({{inf, 0, 0}, {}}), std::invalid_argument);
	EXPECT_THROW((void)prepared.mPotential->Retract({}, {}, {0, nan, 0}), std::invalid_argument);
	const double max = std::numeric_limits<double>::max();
	EXPECT_FALSE(prepared.mPotential->Retract({}, {}, {max, max, 0}));
	EXPECT_FALSE(prepared.mPotential->Evaluate({{max, 0, 0}, {}}));
}

TEST(FreeRigidPotential, PreservesNormalStiffnessWhenReciprocalSquareIsSubnormal)
{
	const double h = 1.125 * 0x1p537;
	const double mass = 0x1p1020;
	const double reciprocal = 1 / h;
	ASSERT_EQ(std::fpclassify(reciprocal * reciprocal), FP_SUBNORMAL);
	const double expected = (mass / h) / h;
	ASSERT_TRUE(std::isnormal(expected));
	const RigidBodyProperties body(mass, {}, mass * Mat3::Identity());
	const auto				  state = RigidBodyState::FromWorldKinematics({}, {}, {});
	const auto				  prepared = FreeRigidPotential::Prepare(body, state, {}, h);
	ASSERT_TRUE(prepared.mPotential);
	const auto evaluation = prepared.mPotential->Evaluate({});
	ASSERT_TRUE(evaluation);
	const Eigen::Matrix3d reference = expected * Eigen::Matrix3d::Identity();
	const double		  translationError = Error(evaluation->mTranslationHessian, reference) / expected;
	const double		  rotationError = Error(evaluation->mRotationHessian, reference) / expected;
	EXPECT_LE(translationError, 4 * std::numeric_limits<double>::epsilon());
	EXPECT_LE(rotationError, 4 * std::numeric_limits<double>::epsilon());
	RecordProperty("translation_relative_error", std::format("{:.15g}", translationError));
	RecordProperty("rotation_relative_error", std::format("{:.15g}", rotationError));
}
} // namespace
