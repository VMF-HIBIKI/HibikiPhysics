#pragma once

#include <HibikiPhysics/Math.h>
#include <HibikiPhysics/Plugin.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace HibikiPhysics
{
enum class BaseKind
{
	FixedBase,
	FloatingBase
};
enum class JointKind
{
	Fixed,
	Revolute,
	Prismatic
};
enum class ClosureKind
{
	Point,
	Orientation,
	Weld
};

// Poses map the zero-position joint frame into the respective link's center-of-mass frame.
struct TreeJoint
{
	std::size_t mParent = 0, mChild = 0;
	JointKind	mKind = JointKind::Fixed;
	Transform	mParentFromJoint, mChildFromJoint;
	Vec3		mAxis{0, 0, 1}; // Unit axis in the zero-position joint frame for moving joints.
};

struct ClosureEdge
{
	std::size_t mLinkA = 0, mLinkB = 0;
	Transform	mLinkAFromAnchor, mLinkBFromAnchor;
	ClosureKind mKind = ClosureKind::Point;
};

struct MultibodyDescription
{
	std::size_t				 mLinkCount = 1, mRoot = 0;
	BaseKind				 mBaseKind = BaseKind::FixedBase;
	Transform				 mRootReferencePose;
	std::vector<TreeJoint>	 mJoints;
	std::vector<ClosureEdge> mClosures;
};

struct MultibodyState
{
	std::optional<Transform> mFloatingRoot; // Absolute world pose, required for a floating base.
	std::vector<double>		 mJoints;		// Moving tree edges in declaration order, meters or radians.
};

struct ClosureRows
{
	std::size_t mFirst = 0, mCount = 0;
	ClosureKind mKind = ClosureKind::Point;
};

struct KinematicsResult
{
	std::size_t			   mTangentSize = 0, mConstraintRowCount = 0;
	std::vector<Transform> mLinkPoses;
	// Row-major (6 * link count) by mTangentSize. Per link: world linear then world angular.
	std::vector<double> mLinkJacobians;
	// Point rows are in world coordinates. Orientation rows are Log(B^-1 A) in anchor B.
	// Weld stacks point then orientation. Orientation logs within 1e-8 radians of pi throw domain_error.
	std::vector<double>		 mResidual, mConstraintJacobian;
	std::vector<ClosureRows> mClosureRows;
};

struct KinematicsDiagnosticOptions
{
	double					   mPositionTolerance = 1e-9, mOrientationTolerance = 1e-9;
	double					   mRankAbs = 0;
	std::optional<double>	   mRankRel; // Default: 64 * epsilon * max(1, rows, columns).
	std::optional<std::size_t> mExpectedRegularRank;
	// Positive multipliers W and D in W G D. Empty vectors select all ones.
	std::vector<double> mRowScales, mColumnScales;
};

struct ClosureError
{
	std::optional<double> mPositionNorm, mOrientationNorm;
	bool				  mPositionExceeded = false, mOrientationExceeded = false;
};

struct KinematicsDiagnostics
{
	bool					  mConsistent = true;
	std::vector<ClosureError> mClosureErrors;
	std::vector<double>		  mResidual;
	std::size_t				  mRank = 0, mDependentRowCount = 0, mNullity = 0;
	std::optional<bool>		  mRankDrop; // Disengaged when no reference rank was supplied.
	double					  mThreshold = 0;
	std::vector<double>		  mPivotMagnitudes;
	std::vector<std::size_t>  mIndependentRows, mDependentRows;
};

// Compiled objects own the model and support concurrent const evaluations.
class CompiledMultibody
{
  public:
	virtual ~CompiledMultibody() = default;
	[[nodiscard]] virtual std::size_t GetLinkCount() const = 0;
	[[nodiscard]] virtual std::size_t GetTangentSize() const = 0;
	[[nodiscard]] virtual std::size_t GetConstraintRowCount() const = 0;
	// Moving columns follow the optional six floating-base columns. Fixed edges have no column.
	[[nodiscard]] virtual std::optional<std::size_t> GetJointColumn(std::size_t inEdge) const = 0;
	[[nodiscard]] virtual ClosureRows				 GetClosureRows(std::size_t inEdge) const = 0;
	[[nodiscard]] virtual MultibodyState			 MakeDefaultState() const = 0;
	// Floating root increment: world translation, world left rotation vector, then joint increments.
	[[nodiscard]] virtual MultibodyState		Retract(const MultibodyState &inState, std::span<const double> inDelta) const = 0;
	[[nodiscard]] virtual KinematicsResult		Evaluate(const MultibodyState &inState) const = 0;
	[[nodiscard]] virtual KinematicsDiagnostics Diagnose(const MultibodyState &inState, const KinematicsDiagnosticOptions &inOptions = {}) const = 0;
};

class MultibodyKinematicsProvider
{
  public:
	virtual ~MultibodyKinematicsProvider() = default;
	[[nodiscard]] virtual std::unique_ptr<const CompiledMultibody> Build(const MultibodyDescription &inDescription) const = 0;
};

[[nodiscard]] const CapabilitySlot<MultibodyKinematicsProvider> &MultibodyKinematicsSlot();
[[nodiscard]] CapabilityRegistration							 CpuMultibodyKinematicsPlugin();
} // namespace HibikiPhysics
