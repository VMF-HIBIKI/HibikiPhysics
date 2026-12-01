#include <HibikiPhysics/MultibodyKinematics.h>

#include <cmath>
#include <iostream>
#include <numbers>

int main()
{
	using namespace HibikiPhysics;
	CapabilityConfig config;
	config.Add(CpuMultibodyKinematicsPlugin());
	bool	   correct = false;
	auto	   pendulum = MakePlugin([&](const MultibodyKinematicsProvider &kinematics)
									 {
		MultibodyDescription description;
		description.mLinkCount = 2;
		// A two-meter rod has its joint one meter to the left of its center of mass.
		description.mJoints.push_back({0, 1, JointKind::Revolute, {}, Transform({-1, 0, 0}, {}), {0, 0, 1}});
		const auto model = kinematics.Build(description);
		auto state = model->MakeDefaultState();
		state.mJoints[0] = std::numbers::pi / 2;
		const auto result = model->Evaluate(state);
		const auto center = result.mLinkPoses[1].GetPosition();
		const Vec3 velocity{result.mLinkJacobians[6], result.mLinkJacobians[7], result.mLinkJacobians[8]};
		std::cout << "Center (m): " << center.mX << ' ' << center.mY << ' ' << center.mZ
		          << "\nLinear Jacobian (m/rad): " << velocity.mX << ' ' << velocity.mY << ' ' << velocity.mZ << '\n';
		correct = (center - Vec3{0, 1, 0}).Length() < 1e-12 && (velocity - Vec3{-1, 0, 0}).Length() < 1e-12; }, MultibodyKinematicsSlot());
	const auto context = config.Mount(pendulum);
	return correct ? 0 : 1;
}
