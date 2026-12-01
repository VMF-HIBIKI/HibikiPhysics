#include <HibikiPhysics/FreeRigidStep.h>
#include <Eigen/Geometry>
#include <Eigen/LU>
#include <gtest/gtest.h>
#include <format>
#include <limits>

namespace
{
using namespace HibikiPhysics;
const std::array Refinements{32, 64, 128, 256};
const Vec3		 CuboidInertia{0.545, 1.1225, 1.4225};
const Vec3		 InitialSpin{1.1, -0.8, 1.4};
constexpr double Epsilon = std::numeric_limits<double>::epsilon();

Eigen::Vector3d ToEigen(Vec3 vector)
{
	return {vector.mX, vector.mY, vector.mZ};
}

Eigen::Quaterniond ToEigen(const Quat &rotation)
{
	const auto [w, x, y, z] = rotation.ToWXYZ();
	return {w, x, y, z};
}

double AngleError(const Eigen::Quaterniond &actual, const Eigen::Quaterniond &reference)
{
	const Eigen::Quaterniond relative = reference.conjugate() * actual;
	return 2 * std::atan2(relative.vec().norm(), std::abs(relative.w()));
}

TEST(FreeRigidTrajectory, GravityAndExternalForceFollowImplicitEulerClosedForm)
{
	const RigidBodyProperties body(2, {0.1, -0.2, 0.3}, Mat3::Identity());
	const Vec3				  position{0.2, 0.7, -0.3}, velocity{0.6, -0.4, 1};
	const Vec3				  gravity{0, -9.81, 0};
	double					  positionError = 0, velocityError = 0;
	for (const Vec3 force : {Vec3{}, Vec3{1, 2, -1}})
	{
		const Vec3 acceleration = gravity + 0.5 * force;
		for (const int steps : Refinements)
		{
			auto		 state = RigidBodyState::FromWorldKinematics({position, {}}, velocity, {});
			const double h = 1. / steps;
			const Vec3	 discretePosition = position + velocity + (0.5 * (1 + h)) * acceleration;
			const Vec3	 exactPosition = position + velocity + 0.5 * acceleration;
			for (int step = 0; step < steps; ++step)
			{
				const auto result = SolveFreeRigidStep(body, state, {gravity, force, {}}, h);
				ASSERT_TRUE(result.mNextState);
				state = *result.mNextState;
			}
			velocityError = std::max(velocityError, (state.GetLinearVelocityWorld() - velocity - acceleration).Length());
			positionError = std::max(positionError, (state.GetComPose().GetPosition() - discretePosition).Length());
			EXPECT_NEAR((state.GetComPose().GetPosition() - exactPosition).Length(), 0.5 * h * acceleration.Length(), 1e-12);
		}
	}
	EXPECT_LE(velocityError, 1e-12);
	EXPECT_LE(positionError, 1e-12);
	RecordProperty("max_position_discrete_error", std::format("{:.15g}", positionError));
	RecordProperty("max_velocity_error", std::format("{:.15g}", velocityError));
}

TEST(FreeRigidTrajectory, PrincipalAxisAndSphericalBodyFollowCayleyClosedForm)
{
	const auto	 start = ToQuat(Exp({0.37, 0.08, -0.3}));
	const double speed = 1.3;
	double		 maxDiscreteAngleError = 0;
	for (const auto &tensor : {Mat3::Identity(), Mat3::Diagonal(CuboidInertia)})
	{
		const RigidBodyProperties body(3, {}, tensor);
		const Vec3				  axis = tensor(0, 0) == 1 ? (1 / std::sqrt(14.)) * Vec3{1, -2, 3} : Vec3{0, 1, 0};
		for (const int steps : Refinements)
		{
			const double			 h = 1. / steps;
			auto					 state = RigidBodyState::FromWorldKinematics({{}, start}, {}, start.Rotate(speed * axis));
			const double			 angle = steps * 2 * std::atan(0.5 * h * speed);
			const Eigen::Quaterniond discrete = ToEigen(start) * Eigen::Quaterniond(Eigen::AngleAxisd(angle, ToEigen(axis)));
			const Eigen::Quaterniond exact = ToEigen(start) * Eigen::Quaterniond(Eigen::AngleAxisd(speed, ToEigen(axis)));
			for (int step = 0; step < steps; ++step)
			{
				const auto result = SolveFreeRigidStep(body, state, {}, h);
				ASSERT_TRUE(result.mNextState);
				state = *result.mNextState;
				EXPECT_LE((state.GetAngularVelocityBody() - speed * axis).Length(), 1e-12);
				EXPECT_LE((state.GetAngularVelocityWorld() - start.Rotate(speed * axis)).Length(), 1e-12);
			}
			const Eigen::Quaterniond actual = ToEigen(state.GetComPose().GetRotation());
			maxDiscreteAngleError = std::max(maxDiscreteAngleError, AngleError(actual, discrete));
			EXPECT_NEAR(AngleError(actual, exact), speed - angle, 1e-12);
		}
	}
	EXPECT_LE(maxDiscreteAngleError, 1e-12);
	RecordProperty("max_discrete_angle_error", std::format("{:.15g}", maxDiscreteAngleError));
}

TEST(FreeRigidTrajectory, PreservesPrincipalAxisOfIllConditionedNonDiagonalPlate)
{
	const double smallInertia = 0x1p-51;
	Mat3		 inertia = Mat3::Diagonal({0.5 + smallInertia, 0.5 + smallInertia, 1});
	inertia(0, 1) = inertia(1, 0) = -0.5;
	const RigidBodyProperties body(1, {}, inertia);
	const Vec3				  initialSpin{1, 1, 0};
	const auto				  initial = RigidBodyState::FromWorldKinematics({}, {}, initialSpin);
	const double			  h = 1e-4;
	const auto				  result = SolveFreeRigidStep(body, initial, {}, h);
	ASSERT_TRUE(result.mNextState);
	const auto	&next = *result.mNextState;
	const double spinError = (next.GetAngularVelocityBody() - initialSpin).Length();
	EXPECT_LE(spinError, 4 * Epsilon);
	const double energyBefore = 0.5 * initialSpin.Dot(inertia * initialSpin);
	const Vec3	 newSpin = next.GetAngularVelocityBody();
	EXPECT_NEAR(0.5 * newSpin.Dot(inertia * newSpin), energyBefore, 4 * Epsilon * energyBefore);
	const Eigen::Quaterniond expected(Eigen::AngleAxisd(2 * std::atan(0.5 * h * std::sqrt(2.)), ToEigen(initialSpin).normalized()));
	const double			 poseError = AngleError(ToEigen(next.GetComPose().GetRotation()), expected);
	EXPECT_LE(poseError, 4 * Epsilon * h);
	RecordProperty("spin_error", std::format("{:.15g}", spinError));
	RecordProperty("pose_error", std::format("{:.15g}", poseError));
}

TEST(FreeRigidTrajectory, WithholdsUncertifiableNonPrincipalPlatePrediction)
{
	const double smallInertia = 0x1p-51;
	Mat3		 inertia = Mat3::Diagonal({0.5 + smallInertia, 0.5 + smallInertia, 1});
	inertia(0, 1) = inertia(1, 0) = -0.5;
	const RigidBodyProperties body(1, {}, inertia);
	const Vec3				  spin{1, 0, 1};
	const auto				  initial = RigidBodyState::FromWorldKinematics({}, {}, spin);
	const auto				  result = SolveFreeRigidStep(body, initial, {}, 1e-4);
	EXPECT_EQ(result.mStatus, RigidStepStatus::NumericalFailure);
	EXPECT_EQ(result.mDiagnostics.mFailureStage, RigidFailureStage::Prepare);
	EXPECT_FALSE(result.mNextState);
	EXPECT_EQ((initial.GetAngularVelocityBody() - spin).Length(), 0);
}

TEST(FreeRigidTrajectory, ConstantAxialTorqueHasFirstOrderPoseConvergence)
{
	const RigidBodyProperties body(3, {}, Mat3::Diagonal(CuboidInertia));
	const Quat				  start = ToQuat(Exp({0.37, 0.08, -0.3}));
	const Vec3				  axis{0, 0, 1};
	constexpr double		  spin = 0.6, acceleration = 0.8;
	const double			  inertia = CuboidInertia.mZ;
	const double			  torque = inertia * acceleration;
	const RigidStepLoads	  loads{{}, {}, start.Rotate(torque * axis)};
	double					  previous = 0, maxTorqueDefect = 0;
	for (const int steps : Refinements)
	{
		auto		 state = RigidBodyState::FromWorldKinematics({{}, start}, {}, start.Rotate(spin * axis));
		const double h = 1. / steps;
		for (int step = 0; step < steps; ++step)
		{
			const double predictedAngle = 2 * std::atan(0.5 * h * state.GetAngularVelocityBody().mZ);
			const Quat	 before = state.GetComPose().GetRotation();
			const auto	 result = SolveFreeRigidStep(body, state, loads, h);
			ASSERT_TRUE(result.mNextState);
			state = *result.mNextState;
			const auto [w, x, y, z] = (before.Inverse() * state.GetComPose().GetRotation()).ToWXYZ();
			EXPECT_NEAR(x, 0, 1e-12);
			EXPECT_NEAR(y, 0, 1e-12);
			const double angle = 2 * std::atan2(z, w);
			maxTorqueDefect = std::max(maxTorqueDefect, std::abs(inertia * std::sin(angle - predictedAngle) / (h * h) - torque * std::cos(angle)));
		}
		const Eigen::Quaterniond exact = ToEigen(start) * Eigen::Quaterniond(Eigen::AngleAxisd(spin + 0.5 * acceleration, ToEigen(axis)));
		const double			 poseError = AngleError(ToEigen(state.GetComPose().GetRotation()), exact);
		const double			 spinError = (state.GetAngularVelocityBody() - (spin + acceleration) * axis).Length();
		EXPECT_LE(spinError, h);
		EXPECT_LE(poseError, h);
		RecordProperty(std::format("axial_pose_error_{}", steps), std::format("{:.15g}", poseError));
		RecordProperty(std::format("axial_spin_error_{}", steps), std::format("{:.15g}", spinError));
		if (previous != 0)
		{
			const double order = std::log2(previous / poseError);
			RecordProperty(std::format("axial_pose_order_{}", steps), std::format("{:.15g}", order));
			EXPECT_GE(order, 0.9);
			EXPECT_LE(order, 1.1);
		}
		previous = poseError;
	}
	EXPECT_LE(maxTorqueDefect, 3e-10);
	RecordProperty("max_axial_torque_defect", std::format("{:.15g}", maxTorqueDefect));
}

TEST(FreeRigidTrajectory, NonAxialTorqueIsAppliedInWorldCoordinates)
{
	const Mat3				  inertia = Mat3::Diagonal(CuboidInertia);
	const RigidBodyProperties body(3, {}, inertia);
	const Quat				  start = ToQuat(Exp({0.37, 0.08, -0.3}));
	const auto				  initial = RigidBodyState::FromWorldKinematics({{}, start}, {}, start.Rotate(InitialSpin));
	const Vec3				  torque{0.7, -0.4, 1.2};
	const Vec3				  initialMomentum = start.Rotate(inertia * initial.GetAngularVelocityBody());
	double					  previous = 0;
	for (const int steps : Refinements)
	{
		const double h = 1. / steps;
		const auto	 result = SolveFreeRigidStep(body, initial, {{}, {}, torque}, h);
		ASSERT_TRUE(result.mNextState);
		const auto	&state = *result.mNextState;
		const Vec3	 finalMomentum = state.GetComPose().GetRotation().Rotate(inertia * state.GetAngularVelocityBody());
		const double error = ((1 / h) * (finalMomentum - initialMomentum) - torque).Length();
		RecordProperty(std::format("non_axial_torque_error_{}", steps), std::format("{:.15g}", error));
		EXPECT_LE(error, 8 * h);
		if (previous != 0)
			EXPECT_LT(error, 0.6 * previous);
		previous = error;
	}
}

using ReferenceVector = Eigen::Matrix<double, 7, 1>;

ReferenceVector ReferenceDerivative(const ReferenceVector &state)
{
	const Eigen::Vector3d	 inertia = ToEigen(CuboidInertia);
	const Eigen::Quaterniond q(state[3], state[0], state[1], state[2]);
	const Eigen::Vector3d	 u = state.tail<3>();
	const Eigen::Quaterniond velocity(0, u.x(), u.y(), u.z());
	ReferenceVector			 derivative;
	derivative.head<4>() = 0.5 * (q * velocity).coeffs();
	derivative.tail<3>() = -u.cross(inertia.cwiseProduct(u)).cwiseQuotient(inertia);
	return derivative;
}

ReferenceVector ReferenceAtOneSecond(int steps)
{
	ReferenceVector state;
	state << 0, 0, 0, 1, InitialSpin.mX, InitialSpin.mY, InitialSpin.mZ;
	const double h = 1. / steps;
	for (int step = 0; step < steps; ++step)
	{
		const ReferenceVector a = ReferenceDerivative(state);
		const ReferenceVector b = ReferenceDerivative(state + 0.5 * h * a);
		const ReferenceVector c = ReferenceDerivative(state + 0.5 * h * b);
		const ReferenceVector d = ReferenceDerivative(state + h * c);
		state += (h / 6) * (a + 2 * b + 2 * c + d);
		state.head<4>().normalize();
	}
	return state;
}

Eigen::Quaterniond ReferenceRotation(const ReferenceVector &state)
{
	return {state[3], state[0], state[1], state[2]};
}

TEST(FreeRigidTrajectory, AsymmetricCuboidRefinement)
{
	const Mat3				  inertia = Mat3::Diagonal(CuboidInertia);
	const RigidBodyProperties body(3, {}, inertia);
	const ReferenceVector	  coarse = ReferenceAtOneSecond(1024), reference = ReferenceAtOneSecond(2048);
	const double			  referenceAngleError = AngleError(ReferenceRotation(coarse), ReferenceRotation(reference));
	const double			  referenceRateError = (coarse.tail<3>() - reference.tail<3>()).norm();
	EXPECT_LT(referenceAngleError, 1e-10);
	EXPECT_LT(referenceRateError, 1e-10);
	RecordProperty("reference_angle_error", std::format("{:.15g}", referenceAngleError));
	RecordProperty("reference_rate_error", std::format("{:.15g}", referenceRateError));
	const Vec3			  baseMomentum = inertia * InitialSpin;
	const double		  baseEnergy = 0.5 * InitialSpin.Dot(baseMomentum);
	std::array<double, 4> previous{};
	double				  maxEulerResidual = 0, maxEnergyDefect = 0, maxMomentumDefect = 0;
	for (const int steps : Refinements)
	{
		auto		 state = RigidBodyState::FromWorldKinematics({}, {}, InitialSpin);
		const double h = 1. / steps;
		double		 worstEnergy = 0, worstMomentum = 0;
		for (int step = 0; step < steps; ++step)
		{
			const auto result = SolveFreeRigidStep(body, state, {}, h);
			ASSERT_TRUE(result.mNextState);
			const auto	&next = *result.mNextState;
			const Vec3	 u = state.GetAngularVelocityBody(), v = next.GetAngularVelocityBody();
			const Vec3	 b = inertia * u, newB = inertia * v, diff = v - u;
			const double oldEnergy = 0.5 * u.Dot(b), energy = 0.5 * v.Dot(newB);
			EXPECT_LE(energy, oldEnergy + 128 * Epsilon * std::max(1., baseEnergy));
			maxEnergyDefect = std::max(maxEnergyDefect, std::abs(energy - oldEnergy + 0.5 * diff.Dot(inertia * diff)));
			maxEulerResidual = std::max(maxEulerResidual, (newB - h * b.Cross(v) - b).Length());

			const Quat			  rotation = state.GetComPose().GetRotation(), newRotation = next.GetComPose().GetRotation();
			const Eigen::Vector3d av = h * ToEigen(v);
			Eigen::Matrix3d		  a;
			a << 0, -av.z(), av.y(), av.z(), 0, -av.x(), -av.y(), av.x(), 0;
			const Eigen::Vector3d expectedChange = -0.5 * (ToEigen(rotation) * (Eigen::Matrix3d::Identity() - 0.5 * a).partialPivLu().solve(a * a * ToEigen(b)));
			const Vec3			  worldMomentum = newRotation.Rotate(newB);
			const Eigen::Vector3d change = ToEigen(worldMomentum - rotation.Rotate(b));
			maxMomentumDefect = std::max(maxMomentumDefect, (change - expectedChange).norm());
			worstEnergy = std::max(worstEnergy, std::abs(energy - baseEnergy) / baseEnergy);
			worstMomentum = std::max(worstMomentum, (worldMomentum - baseMomentum).Length() / baseMomentum.Length());
			state = next;
		}
		const std::array errors{AngleError(ToEigen(state.GetComPose().GetRotation()), ReferenceRotation(reference)),
								(ToEigen(state.GetAngularVelocityBody()) - reference.tail<3>()).norm(), worstEnergy, worstMomentum};
		const std::array labels{"angle", "angular_velocity", "energy_drift", "momentum_drift"};
		for (std::size_t i = 0; i < errors.size(); ++i)
		{
			RecordProperty(std::format("{}_{}", labels[i], steps), std::format("{:.15g}", errors[i]));
			if (previous[i] != 0)
			{
				EXPECT_LT(errors[i], previous[i]);
				const double order = std::log2(previous[i] / errors[i]);
				RecordProperty(std::format("{}_order_{}", labels[i], steps), std::format("{:.15g}", order));
				if (i < 2 || steps >= 128)
				{
					EXPECT_GE(order, 0.9);
					EXPECT_LE(order, 1.1);
				}
			}
		}
		previous = errors;
	}
	EXPECT_LT(referenceAngleError, 0.01 * previous[0]);
	EXPECT_LT(referenceRateError, 0.01 * previous[1]);
	EXPECT_LE(maxEulerResidual, 512 * Epsilon * baseMomentum.Length());
	EXPECT_LE(maxEnergyDefect, 512 * Epsilon * baseEnergy);
	EXPECT_LE(maxMomentumDefect, 512 * Epsilon * baseMomentum.Length());
	RecordProperty("max_euler_residual", std::format("{:.15g}", maxEulerResidual));
	RecordProperty("max_energy_defect", std::format("{:.15g}", maxEnergyDefect));
	RecordProperty("max_momentum_defect", std::format("{:.15g}", maxMomentumDefect));
}

TEST(FreeRigidTrajectory, LocalIncrementPreservesVelocityAndQuaternionSignAtLargePosition)
{
	const RigidBodyProperties body(1, {}, Mat3::Diagonal(CuboidInertia));
	const Vec3				  position{1e32, -1e32, 1e32}, velocity{1, -2, 3};
	const auto				  q = ToQuat(Exp({0.7, 0.4, -0.2}));
	const auto [w, x, y, z] = q.ToWXYZ();
	const auto negative = Quat::FromWXYZ({-w, -x, -y, -z});
	const Vec3 angular = q.Rotate(InitialSpin);
	const auto plus = RigidBodyState::FromWorldKinematics({position, q}, velocity, angular);
	const auto minus = RigidBodyState::FromWorldKinematics({position, negative}, velocity, angular);
	const auto first = SolveFreeRigidStep(body, plus, {}, 0.125), second = SolveFreeRigidStep(body, minus, {}, 0.125);
	ASSERT_TRUE(first.mNextState);
	ASSERT_TRUE(second.mNextState);
	EXPECT_EQ((first.mNextState->GetComPose().GetPosition() - position).Length(), 0);
	EXPECT_EQ((first.mNextState->GetLinearVelocityWorld() - velocity).Length(), 0);
	EXPECT_LE((first.mNextState->GetAngularVelocityBody() - second.mNextState->GetAngularVelocityBody()).Length(), 1e-12);
	EXPECT_NEAR(ToEigen(first.mNextState->GetComPose().GetRotation()).dot(ToEigen(second.mNextState->GetComPose().GetRotation())), -1, 1e-12);
}
} // namespace
