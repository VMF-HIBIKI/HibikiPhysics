#include <HibikiPhysics/FreeRigidStep.h>
#include <Eigen/Dense>
#include <gtest/gtest.h>
#include <format>

namespace
{
using namespace HibikiPhysics;
using Vector6 = Eigen::Matrix<double, 6, 1>;
using Matrix6 = Eigen::Matrix<double, 6, 6>;

Eigen::Matrix3d ToEigen(const Mat3 &matrix)
{
	return Eigen::Map<const Eigen::Matrix<double, 3, 3, Eigen::RowMajor>>(matrix.mElements.data());
}

Vec3 ToVec3(const Eigen::Vector3d &vector)
{
	return {vector.x(), vector.y(), vector.z()};
}

Vector6 Gradient(const RigidPotentialEvaluation &value)
{
	const auto [x, y, z] = value.mTranslationGradient;
	const auto [a, b, c] = value.mRotationGradient;
	return (Vector6() << x, y, z, a, b, c).finished();
}

double RelativeOrAbsoluteError(const Vector6 &actual, const Vector6 &expected)
{
	return (actual - expected).norm() / std::max({1., actual.norm(), expected.norm()});
}

Eigen::Matrix3d LeftJacobian(const Eigen::Vector3d &phi)
{
	const double		  t = phi.norm(), t2 = t * t;
	const Eigen::Matrix3d p = ToEigen(Skew(ToVec3(phi)));
	const double		  a = t <= 1e-4 ? 0.5 - t2 / 24 + t2 * t2 / 720 : (1 - std::cos(t)) / t2;
	const double		  b = t <= 1e-4 ? 1. / 6 - t2 / 120 + t2 * t2 / 5040 : (t - std::sin(t)) / (t2 * t);
	return Eigen::Matrix3d::Identity() + a * p + b * p * p;
}

TEST(FreeRigidDerivative, FixedChartGradientAndHessianMatchFiniteDifferences)
{
	const auto				  axes = ToMat3(Quat::FromAxisAngle({1, 2, -1}, 0.4));
	const RigidBodyProperties body(3, {}, axes * Mat3::Diagonal({0.545, 1.1225, 1.4225}) * axes.Transpose());
	const auto				  rotation = ToQuat(Exp({0.37, 0.08, -0.3}));
	const auto				  state = RigidBodyState::FromWorldKinematics({{0.6, -0.5, 0.1}, rotation}, {1, -2, 3}, rotation.Rotate({1.1, -0.8, 1.4}));
	const auto				  prepared = FreeRigidPotential::Prepare(body, state, {{0, -9.8, 0}, {2, -1, 0}, {0.7, -0.4, 1.2}}, 0.12);
	const auto				  free = FreeRigidPotential::Prepare(body, state, {}, 0.12);
	ASSERT_TRUE(prepared.mPotential);
	ASSERT_TRUE(free.mPotential);

	double	   gradientError = 0, hessianError = 0, crossError = 0, asymmetry = 0;
	bool	   exercisedRelative = false;
	const auto check = [&](const FreeRigidPotential &potential, const RigidTrial &base)
	{
		const auto centered = potential.Evaluate(base);
		ASSERT_TRUE(centered);
		const Vector6 gradient = Gradient(*centered);
		Matrix6		  hessian = Matrix6::Zero();
		hessian.topLeftCorner<3, 3>() = ToEigen(centered->mTranslationHessian);
		hessian.bottomRightCorner<3, 3>() = ToEigen(centered->mRotationHessian);
		hessian.topRightCorner<3, 3>() = ToEigen(centered->mMixedHessian);
		hessian.bottomLeftCorner<3, 3>() = hessian.topRightCorner<3, 3>().transpose();
		EXPECT_DOUBLE_EQ(hessian.topRightCorner(3, 3).norm(), 0);
		asymmetry = std::max(asymmetry, (hessian - hessian.transpose()).cwiseAbs().maxCoeff());
		exercisedRelative |= gradient.norm() > 1;
		const auto sample = [&](const Vector6 &offset)
		{
			return potential.Evaluate(potential.Retract(base, ToVec3(offset.head<3>()), ToVec3(offset.tail<3>())).value()).value();
		};
		const auto fixedGradient = [&](const Vector6 &offset, const RigidPotentialEvaluation &evaluation)
		{
			Vector6 g = Gradient(evaluation);
			g.tail<3>() = (LeftJacobian(offset.tail<3>()).transpose() * g.tail<3>()).eval();
			return g;
		};
		constexpr double delta = 1e-5;
		constexpr double mixedDelta = 2e-4;
		const Vector6	 direction = (Vector6() << 0.6, -0.4, 0.5, 0.1, -0.2, -0.4).finished().normalized();
		const Vector6	 other = (Vector6() << -0.3, 0.2, -0.4, 0.8, 0.5, 0.1).finished().normalized();
		Vector6			 gradientFD;
		for (Eigen::Index k = 0; k <= 6; ++k)
		{
			const Vector6 p = k < 6 ? Vector6(Vector6::Unit(k)) : direction;
			const auto	  plus = sample(delta * p), minus = sample(-delta * p);
			const double  derivative = (plus.mEnergy - minus.mEnergy) / (2 * delta);
			if (k < 6)
				gradientFD[k] = derivative;
			const double expected = p.dot(gradient);
			gradientError = std::max(gradientError, std::abs(derivative - expected) / std::max({1., std::abs(derivative), std::abs(expected)}));
			const Vector6 hvp = (fixedGradient(delta * p, plus) - fixedGradient(-delta * p, minus)) / (2 * delta);
			hessianError = std::max(hessianError, RelativeOrAbsoluteError(hvp, hessian * p));
			const double mixed = (sample(mixedDelta * (p + other)).mEnergy - sample(mixedDelta * (p - other)).mEnergy -
								  sample(mixedDelta * (-p + other)).mEnergy + sample(-mixedDelta * (p + other)).mEnergy) /
								 (4 * mixedDelta * mixedDelta);
			const double exact = p.dot(hessian * other);
			crossError = std::max(crossError, std::abs(mixed - exact) / std::max({1., std::abs(mixed), std::abs(exact)}));
		}
		gradientError = std::max(gradientError, RelativeOrAbsoluteError(gradient, gradientFD));
	};

	check(*prepared.mPotential, {{0.08, -0.05, 0.03}, ToQuat(Exp({0.24, -0.15, 0.31}))});
	// Convert the free prediction back to the step-start chart. Torque does not enter the predictor.
	const auto predicted = SolvePreparedFreeRigidStep(*free.mPotential, {});
	ASSERT_TRUE(predicted.mNextState);
	const auto startOffset = rotation * predicted.mNextState->GetComPose().GetRotation().Inverse();
	check(*prepared.mPotential, {{}, startOffset});
	check(*free.mPotential, {});
	check(*free.mPotential, {{0.08, -0.05, 0.03}, {}});
	EXPECT_TRUE(exercisedRelative);
	EXPECT_LE(gradientError, 1e-7);
	EXPECT_LE(hessianError, 1e-6);
	EXPECT_LE(crossError, 1e-6);
	EXPECT_LE(asymmetry, 1e-12);
	RecordProperty("gradient_error", std::format("{:.15g}", gradientError));
	RecordProperty("hvp_error", std::format("{:.15g}", hessianError));
	RecordProperty("mixed_scalar_error", std::format("{:.15g}", crossError));
	RecordProperty("hessian_asymmetry", std::format("{:.15g}", asymmetry));
}

TEST(FreeRigidDerivative, TorqueAtRestIsNegativeWorldGradientAndKeepsOriginalPotential)
{
	const RigidBodyProperties body(2, {}, Mat3::Diagonal({1, 1.5, 2}));
	const auto				  state = RigidBodyState::FromWorldKinematics({{}, ToQuat(Exp({0.8, -0.2, 0.1}))}, {}, {});
	const Vec3				  torque{2, -1, 3};
	const auto				  loaded = FreeRigidPotential::Prepare(body, state, {{}, {}, torque}, 0.3);
	const auto				  free = FreeRigidPotential::Prepare(body, state, {}, 0.3);
	ASSERT_TRUE(loaded.mPotential);
	ASSERT_TRUE(free.mPotential);
	EXPECT_EQ((loaded.mPotential->Evaluate({})->mRotationGradient + torque).Length(), 0);
	const Vec3		 axis = (1 / torque.Length()) * torque;
	const RigidTrial trial{{}, Quat::FromAxisAngle(axis, 0.7)};
	EXPECT_NEAR(loaded.mPotential->Evaluate(trial)->mEnergy - free.mPotential->Evaluate(trial)->mEnergy, -torque.Length() * std::sin(0.7), 1e-12);
}
} // namespace
