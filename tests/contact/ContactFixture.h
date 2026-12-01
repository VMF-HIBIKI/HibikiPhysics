#pragma once

#include <HibikiPhysics/ContactSolver.h>
#include <gtest/gtest.h>
#include <cmath>

namespace ContactTest
{
using namespace HibikiPhysics;
inline ContactSolveResult SolveContact(const ContactStepInput &input, const ContactSolveOptions &options = {})
{
	CapabilityConfig config;
	config.Add(SemismoothContactSolverPlugin());
	ContactSolveResult result;
	auto			   test = MakePlugin([&](const ContactSolver &solver)
										 { result = solver.Solve(input, options); }, ContactSolverSlot());
	const auto		   scope = config.Mount(test);
	return result;
}
// Unit mass and a 0.01 s step. The samples carry ten newtons in total.
inline constexpr double Stiffness = 10000;
inline auto				Potential(Transform reference, Vec3 load)
{
	return [=](const Transform &pose)
	{
		const Vec3 dx = pose.GetPosition() - reference.GetPosition();
		const Mat3 q = ToMat3(pose.GetRotation() * reference.GetRotation().Inverse());
		const Vec3 g{q(2, 1) - q(1, 2), q(0, 2) - q(2, 0), q(1, 0) - q(0, 1)};
		return RigidPotentialEvaluation{0.5 * Stiffness * dx.Dot(dx) - load.Dot(dx) + 10 * (3 - q.Trace()), Stiffness * dx - load, 10 * g, Stiffness * Mat3::Identity(), {}, 10 * (Mat3::Identity() * q.Trace() - 0.5 * (q + q.Transpose()))};
	};
}
inline std::vector<ContactSample> Supports(std::size_t count, const Transform &start)
{
	const std::array<Vec3, 4>  corners{{{-0.1, -0.1, 0}, {0.1, 0.1, 0}, {0.1, -0.1, 0}, {-0.1, 0.1, 0}}};
	std::vector<ContactSample> samples(count);
	for (std::size_t i = 0; i < count; ++i)
	{
		auto &s = samples[i];
		s.mFeatureId = 11 + i;
		s.mLocalAnchor = count == 1 ? Vec3{} : corners[i];
		s.mStartPointWorld = start.TransformPoint(s.mLocalAnchor);
		s.mStartGap = s.mStartPointWorld.mZ;
		s.mStiffness = 10000 / static_cast<double>(count);
		s.mFrictionCoefficient = 0.5;
		s.mRho = 1000;
	}
	return samples;
}
inline ContactStepInput Step(const Transform &start, std::span<const ContactSample> samples, Vec3 load)
{
	return {start, start, samples, {}, Potential(start, load), {}};
}
} // namespace ContactTest
