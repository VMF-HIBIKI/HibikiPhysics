#include <HibikiPhysics/ContactSolver.h>
#include <cmath>

using namespace HibikiPhysics;

int main()
{
	const Transform start({0, 0, -0.001}, {});
	ContactSample	point;
	point.mStartPointWorld = start.GetPosition();
	point.mStartGap = -0.001;
	point.mStiffness = 10000;
	point.mFrictionCoefficient = 0.5;
	point.mRho = 1000;
	ContactStepInput input;
	input.mStartPose = input.mInitialPose = start;
	input.mSamples = std::span(&point, 1);
	input.mSmoothPotential = [&](const Transform &pose)
	{
		const auto	 dx = pose.GetPosition() - start.GetPosition();
		const Vec3	 load{4, 0, -10};
		const auto	 rotation = ToMat3(pose.GetRotation());
		const double trace = rotation.Trace();
		const Vec3	 torqueGradient{rotation(2, 1) - rotation(1, 2), rotation(0, 2) - rotation(2, 0), rotation(1, 0) - rotation(0, 1)};
		return RigidPotentialEvaluation{500 * dx.Dot(dx) - load.Dot(dx) + (3 - trace), 1000 * dx - load, torqueGradient, 1000 * Mat3::Identity(), {}, trace * Mat3::Identity() - 0.5 * (rotation + rotation.Transpose())};
	};
	bool			 balanced = false;
	CapabilityConfig config;
	config.Add(SemismoothContactSolverPlugin());
	auto	   example = MakePlugin([&](const ContactSolver &solver)
									{
  const auto result=solver.Solve(input);
  if(result.mStatus==ContactSolveStatus::Converged)
  {
   const auto& contact=result.mSolution->mContacts.front();
   balanced=contact.mState==ContactState::Sticking && std::hypot(contact.mSlip[0],contact.mSlip[1])<=1e-9 && (contact.mTangentForceWorld-Vec3{-4,0,0}).Length()<=1e-7 && std::abs(contact.mNormalLoad-10)<=1e-7;
  } }, ContactSolverSlot());
	const auto scope = config.Mount(example);
	return balanced ? 0 : 1;
}
