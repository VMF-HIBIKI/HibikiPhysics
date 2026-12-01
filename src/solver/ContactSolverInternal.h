#pragma once

#include <HibikiPhysics/ContactSolver.h>
#include <algorithm>
#include <cmath>

namespace HibikiPhysics::ContactDetail
{
using Vector = std::vector<double>;
using Row = std::array<double, 6>;
inline bool Finite(Vec3 v)
{
	return std::isfinite(v.mX) && std::isfinite(v.mY) && std::isfinite(v.mZ);
}
inline bool Finite(const auto &values)
{
	return std::ranges::all_of(values, [](double x)
							   { return std::isfinite(x); });
}
inline double Norm(ContactPair p)
{
	return std::hypot(p[0], p[1]);
}
double		Norm(const Vector &v);
inline bool Exterior(ContactBranch b)
{
	return b == ContactBranch::Exterior || b == ContactBranch::BoundaryExterior;
}
inline bool Boundary(ContactBranch b)
{
	return b == ContactBranch::BoundaryExterior || b == ContactBranch::BoundaryInterior;
}
struct Disk
{
	ContactPair				   mValue{};
	std::array<ContactPair, 2> mDerivative{};
	ContactBranch			   mBranch = ContactBranch::ZeroRadius;
};
Disk Project(ContactPair y, double radius, double tieTolerance, bool exterior);
struct Kinematics
{
	Vec3		mArm;
	double		mGap, mEnergy, mLoad, mCurvature;
	ContactPair mSlip;
};
Kinematics EvaluatePoint(const Transform &start, const Transform &pose, const ContactSample &sample);
Row		   Jacobian(Vec3 arm, Vec3 axis);
Mat3	   Curvature(Vec3 arm, Vec3 axis);
bool	   ValidDimension(std::size_t contacts);
struct Matrix
{
	explicit Matrix(std::size_t n = 0);
	std::size_t mSize;
	Vector		mValues;
	double	   &operator()(std::size_t i, std::size_t j) { return mValues[i * mSize + j]; }
	double		operator()(std::size_t i, std::size_t j) const { return mValues[i * mSize + j]; }
};
struct Decomposition
{
	Matrix					 mColumns, mRight;
	Vector					 mSingular;
	std::vector<std::size_t> mOrder;
	ContactLinearDiagnostics mInfo;
};
std::optional<Decomposition> Factor(const Matrix &matrix, const ContactSolveOptions &options);
Vector						 Direction(const Decomposition &factors, const Vector &rhs, double damping);
double						 LinearResidual(const Matrix &matrix, const Vector &step, const Vector &rhs, double alpha);
struct FrozenPoint
{
	ContactSample mSample;
	double		  mLoad;
	ContactBranch mBranch;
	std::size_t	  mRetries = 0;
};
struct Candidate
{
	Transform				 mPose;
	std::vector<ContactPair> mLambda;
};
struct System
{
	Matrix							mJacobian;
	Vector							mResidual; // physical units
	std::vector<ContactPointResult> mPoints;
	double							mEnergy = 0;
};
std::optional<System> Assemble(const ContactStepInput &input, const ContactSolveOptions &options, const std::vector<FrozenPoint> &points, const Candidate &candidate);
bool				  Inspect(const System &system, const ContactSolveOptions &options, ContactSolveDiagnostics &diagnostics);
ContactSolveStatus	  SolveInner(const ContactStepInput &input, const ContactSolveOptions &options, std::vector<FrozenPoint> &points, Candidate &candidate, ContactSolveDiagnostics &diagnostics);
} // namespace HibikiPhysics::ContactDetail
