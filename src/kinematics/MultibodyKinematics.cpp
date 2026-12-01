#include <HibikiPhysics/MultibodyKinematics.h>
#include "KinematicsDiagnostics.h"

#include <cmath>
#include <limits>
#include <numbers>
#include <string>

namespace HibikiPhysics
{
namespace
{
std::size_t CheckedAdd(std::size_t a, std::size_t b)
{
	if (b > std::numeric_limits<std::size_t>::max() - a)
		throw std::length_error("Multibody dimension sum overflows");
	return a + b;
}

std::size_t CheckedProduct(std::size_t a, std::size_t b)
{
	if (a && b > std::numeric_limits<std::size_t>::max() / a)
		throw std::length_error("Multibody matrix size overflows");
	return a * b;
}

void Invalid(const char *inField, std::size_t inIndex)
{
	throw std::invalid_argument(std::string(inField) + " at index " + std::to_string(inIndex));
}

double Checked(double inValue)
{
	if (!std::isfinite(inValue))
		throw std::overflow_error("Non-finite multibody result");
	return inValue;
}

// Neumaier summation keeps the part of a local offset lost when it is added
// to a large world coordinate. Keep it through the tree and anchor subtraction.
double AddOffset(double inPosition, double inOffset, double &ioCorrection)
{
	const double sum = Checked(inPosition + inOffset);
	ioCorrection += std::abs(inPosition) >= std::abs(inOffset) ? (inPosition - sum) + inOffset : (inOffset - sum) + inPosition;
	return sum;
}

Vec3 AddOffset(Vec3 inPosition, Vec3 inOffset, Vec3 &ioCorrection)
{
	return {AddOffset(inPosition.mX, inOffset.mX, ioCorrection.mX), AddOffset(inPosition.mY, inOffset.mY, ioCorrection.mY), AddOffset(inPosition.mZ, inOffset.mZ, ioCorrection.mZ)};
}

Vec3 ReadColumn(const std::vector<double> &inMatrix, std::size_t inColumns, std::size_t inRow, std::size_t inColumn)
{
	const auto i = inRow * inColumns + inColumn;
	return {inMatrix[i], inMatrix[i + inColumns], inMatrix[i + 2 * inColumns]};
}

void WriteColumn(std::vector<double> &ioMatrix, std::size_t inColumns, std::size_t inRow, std::size_t inColumn, Vec3 inValue)
{
	const auto i = inRow * inColumns + inColumn;
	ioMatrix[i] = Checked(inValue.mX);
	ioMatrix[i + inColumns] = Checked(inValue.mY);
	ioMatrix[i + 2 * inColumns] = Checked(inValue.mZ);
}

struct OrientationLog
{
	Vec3   mPhi;
	double mCoefficient;

	Vec3 Differentiate(Vec3 inLeftIncrement) const
	{
		const Vec3 cross = mPhi.Cross(inLeftIncrement);
		return inLeftIncrement - 0.5 * cross + mCoefficient * mPhi.Cross(cross);
	}
};

OrientationLog ComputeLog(const Quat &inRelative, std::size_t inEdge)
{
	auto [x, y, z, w] = inRelative.ToXYZW();
	const Vec3	 v = (w < 0 ? -1.0 : 1.0) * Vec3{x, y, z};
	const double s = v.Length();
	const double theta = 2 * std::atan2(s, std::abs(w));
	if (std::numbers::pi - theta <= 1e-8)
		throw std::domain_error("Orientation log at pi for closure " + std::to_string(inEdge));
	const double theta2 = theta * theta;
	const double coefficient = theta < 1e-3 ? 1.0 / 12 + theta2 / 720 + theta2 * theta2 / 30240 : (1 - (theta / 2) / std::tan(theta / 2)) / theta2;
	return {v * (s < 1e-6 ? 2 + s * s / 3 : theta / s), coefficient};
}

struct CompiledJoint
{
	TreeJoint				   mJoint;
	Transform				   mJointFromChild;
	std::optional<std::size_t> mColumn;
};

class CpuMultibody final : public CompiledMultibody
{
  public:
	explicit CpuMultibody(const MultibodyDescription &inDescription)
		: mCount(inDescription.mLinkCount), mRoot(inDescription.mRoot), mReference(inDescription.mRootReferencePose),
		  mFloating(inDescription.mBaseKind == BaseKind::FloatingBase), mColumns(mFloating ? 6 : 0)
	{
		if (!mCount || mRoot >= mCount)
			Invalid("mRoot outside mLinkCount", mRoot);
		const auto linkRows = CheckedProduct(mCount, 6);
		if (!mFloating && inDescription.mBaseKind != BaseKind::FixedBase)
			throw std::invalid_argument("Invalid mBaseKind");
		if (inDescription.mJoints.size() != mCount - 1)
			throw std::invalid_argument("mJoints must contain mLinkCount - 1 tree edges");
		CompileTree(inDescription.mJoints);
		for (const auto &edge : inDescription.mClosures)
		{
			const auto id = mClosures.size();
			if (edge.mLinkA >= mCount || edge.mLinkB >= mCount || edge.mLinkA == edge.mLinkB)
				Invalid("Closure endpoints", id);
			if (edge.mKind != ClosureKind::Weld && edge.mKind != ClosureKind::Point && edge.mKind != ClosureKind::Orientation)
				Invalid("Closure mKind", id);
			const std::size_t count = edge.mKind == ClosureKind::Weld ? 6 : 3;
			mClosureRows.push_back({mRows, count, edge.mKind});
			mRows = CheckedAdd(mRows, count);
			mClosures.push_back(edge);
		}
		mLinkEntries = CheckedProduct(linkRows, mColumns);
		mConstraintEntries = CheckedProduct(mRows, mColumns);
	}

	std::size_t				   GetLinkCount() const override { return mCount; }
	std::size_t				   GetTangentSize() const override { return mColumns; }
	std::size_t				   GetConstraintRowCount() const override { return mRows; }
	std::optional<std::size_t> GetJointColumn(std::size_t inEdge) const override { return mJoints.at(inEdge).mColumn; }
	ClosureRows				   GetClosureRows(std::size_t inEdge) const override { return mClosureRows.at(inEdge); }

	MultibodyState MakeDefaultState() const override
	{
		return {mFloating ? std::optional(mReference) : std::nullopt, std::vector<double>(mColumns - RootColumns())};
	}

	MultibodyState Retract(const MultibodyState &inState, std::span<const double> inDelta) const override
	{
		Validate(inState);
		if (inDelta.size() != mColumns)
			throw std::invalid_argument("Wrong tangent increment length");
		for (std::size_t i = 0; i < mColumns; ++i)
			if (!std::isfinite(inDelta[i]))
				Invalid("Non-finite tangent increment", i);
		auto updated = inState;
		if (mFloating)
		{
			const Vec3		 rotation{inDelta[3], inDelta[4], inDelta[5]};
			const auto		 angle = Checked(rotation.Length());
			const auto		 dq = angle == 0 ? Quat{} : Quat::FromAxisAngle(rotation, angle);
			const Transform &root = *inState.mFloatingRoot;
			updated.mFloatingRoot.emplace(root.GetPosition() + Vec3{inDelta[0], inDelta[1], inDelta[2]}, dq * root.GetRotation());
		}
		for (std::size_t i = 0; i < updated.mJoints.size(); ++i)
			updated.mJoints[i] = Checked(inState.mJoints[i] + inDelta[RootColumns() + i]);
		return updated;
	}

	KinematicsResult Evaluate(const MultibodyState &inState) const override
	{
		Validate(inState);
		KinematicsResult result;
		result.mTangentSize = mColumns;
		result.mConstraintRowCount = mRows;
		result.mClosureRows = mClosureRows;
		result.mLinkPoses.resize(mCount);
		result.mLinkJacobians.resize(mLinkEntries);
		result.mResidual.resize(mRows);
		result.mConstraintJacobian.resize(mConstraintEntries);
		result.mLinkPoses[mRoot] = inState.mFloatingRoot.value_or(mReference);
		std::vector<Vec3> corrections(mCount);
		for (std::size_t k = 0; k < RootColumns(); ++k)
			result.mLinkJacobians[(6 * mRoot + k) * mColumns + k] = 1;
		for (auto id : mOrder)
			EvaluateJoint(mJoints[id], inState, result, corrections);
		for (std::size_t i = 0; i < mClosures.size(); ++i)
			EvaluateClosure(i, result, corrections);
		for (std::size_t i = 0; i < mCount; ++i)
		{
			auto &pose = result.mLinkPoses[i];
			pose = Transform(pose.GetPosition() + corrections[i], pose.GetRotation());
		}
		return result;
	}

	KinematicsDiagnostics Diagnose(const MultibodyState &inState, const KinematicsDiagnosticOptions &inOptions) const override
	{
		return detail::DiagnoseKinematics(Evaluate(inState), inOptions);
	}

  private:
	std::size_t RootColumns() const { return mFloating ? 6 : 0; }

	void CompileTree(const std::vector<TreeJoint> &inJoints)
	{
		std::vector<std::vector<std::size_t>> children(mCount);
		std::vector<bool>					  hasParent(mCount);
		for (auto joint : inJoints)
		{
			const auto id = mJoints.size();
			if (joint.mParent >= mCount || joint.mChild >= mCount || joint.mParent == joint.mChild)
				Invalid("Tree joint endpoints", id);
			if (joint.mChild == mRoot || hasParent[joint.mChild])
				Invalid("Tree joint mChild already attached or root", id);
			hasParent[joint.mChild] = true;
			std::optional<std::size_t> column;
			if (joint.mKind != JointKind::Fixed)
			{
				if (joint.mKind != JointKind::Revolute && joint.mKind != JointKind::Prismatic)
					Invalid("Tree joint mKind", id);
				const double length = joint.mAxis.Length();
				if (!std::isfinite(length) || std::abs(length - 1) > 1e-12)
					Invalid("Moving joint mAxis must be unit length", id);
				joint.mAxis = joint.mAxis * (1 / length);
				column = mColumns;
				mColumns = CheckedAdd(mColumns, 1);
			}
			children[joint.mParent].push_back(id);
			mJoints.push_back({joint, joint.mChildFromJoint.Inverse(), column});
		}
		mOrder = children[mRoot];
		for (std::size_t i = 0; i < mOrder.size(); ++i)
		{
			const auto &next = children[mJoints[mOrder[i]].mJoint.mChild];
			mOrder.insert(mOrder.end(), next.begin(), next.end());
		}
		if (mOrder.size() != inJoints.size())
		{
			std::vector<bool> reached(mCount);
			reached[mRoot] = true;
			for (auto id : mOrder)
				reached[mJoints[id].mJoint.mChild] = true;
			for (std::size_t id = 0; id < mCount; ++id)
				if (!reached[id])
					Invalid("Link unreachable from root", id);
		}
	}

	void Validate(const MultibodyState &inState) const
	{
		if (inState.mFloatingRoot.has_value() != mFloating)
			throw std::invalid_argument("mFloatingRoot presence must match mBaseKind");
		if (inState.mJoints.size() != mColumns - RootColumns())
			throw std::invalid_argument("Wrong mJoints state length");
		for (std::size_t i = 0; i < inState.mJoints.size(); ++i)
			if (!std::isfinite(inState.mJoints[i]))
				Invalid("Non-finite mJoints position", i);
	}

	void EvaluateJoint(const CompiledJoint &inEdge, const MultibodyState &inState, KinematicsResult &ioResult, std::span<Vec3> ioCorrections) const
	{
		const auto &joint = inEdge.mJoint;
		const auto &parent = ioResult.mLinkPoses[joint.mParent];
		const Quat	jointRotation = parent.GetRotation() * joint.mParentFromJoint.GetRotation();
		Transform	motion;
		Vec3		axis;
		if (inEdge.mColumn)
		{
			axis = jointRotation.Rotate(joint.mAxis);
			const double q = inState.mJoints[*inEdge.mColumn - RootColumns()];
			motion = joint.mKind == JointKind::Revolute ? Transform({}, Quat::FromAxisAngle(joint.mAxis, q)) : Transform(q * joint.mAxis, {});
		}
		const Quat movingRotation = jointRotation * motion.GetRotation();
		const Vec3 jointTravel = jointRotation.Rotate(motion.GetPosition());
		const Vec3 jointToChild = movingRotation.Rotate(inEdge.mJointFromChild.GetPosition());
		const Vec3 parentToJoint = parent.TransformDirection(joint.mParentFromJoint.GetPosition());
		// Opposing joint offsets can cancel after the smaller slider travel has been added.
		Vec3	   armCorrection;
		const Vec3 parentToMovingJoint = AddOffset(parentToJoint, jointTravel, armCorrection);
		const Vec3 armSum = AddOffset(parentToMovingJoint, jointToChild, armCorrection);
		const Vec3 parentToChild = armSum + armCorrection;
		auto	  &correction = ioCorrections[joint.mChild];
		correction = ioCorrections[joint.mParent];
		const Vec3 jointPosition = AddOffset(parent.GetPosition(), parentToJoint, correction);
		const Vec3 movingPosition = AddOffset(jointPosition, jointTravel, correction);
		ioResult.mLinkPoses[joint.mChild] = Transform(AddOffset(movingPosition, jointToChild, correction), movingRotation * inEdge.mJointFromChild.GetRotation());
		auto &a = ioResult.mLinkJacobians;
		for (std::size_t k = 0; k < mColumns; ++k)
		{
			Vec3 omega = ReadColumn(a, mColumns, 6 * joint.mParent + 3, k);
			Vec3 v = ReadColumn(a, mColumns, 6 * joint.mParent, k) + omega.Cross(parentToChild);
			if (inEdge.mColumn == k)
			{
				if (joint.mKind == JointKind::Revolute)
				{
					v = v + axis.Cross(jointToChild);
					omega = omega + axis;
				}
				else
					v = v + axis;
			}
			WriteColumn(a, mColumns, 6 * joint.mChild, k, v);
			WriteColumn(a, mColumns, 6 * joint.mChild + 3, k, omega);
		}
	}

	void EvaluateClosure(std::size_t inId, KinematicsResult &ioResult, std::span<const Vec3> inCorrections) const
	{
		const auto					 &edge = mClosures[inId];
		const auto					 &linkA = ioResult.mLinkPoses[edge.mLinkA];
		const auto					 &linkB = ioResult.mLinkPoses[edge.mLinkB];
		const Vec3					  armA = linkA.TransformDirection(edge.mLinkAFromAnchor.GetPosition());
		const Vec3					  armB = linkB.TransformDirection(edge.mLinkBFromAnchor.GetPosition());
		const auto					  row = mClosureRows[inId].mFirst;
		const auto					  orientationRow = row + (edge.mKind == ClosureKind::Weld ? 3 : 0);
		const auto					  inverseB = (linkB.GetRotation() * edge.mLinkBFromAnchor.GetRotation()).Inverse();
		std::optional<OrientationLog> log;
		if (edge.mKind != ClosureKind::Point)
		{
			const Quat rotationA = linkA.GetRotation() * edge.mLinkAFromAnchor.GetRotation();
			log = ComputeLog(inverseB * rotationA, inId);
			WriteColumn(ioResult.mResidual, 1, orientationRow, 0, log->mPhi);
		}
		if (edge.mKind != ClosureKind::Orientation)
		{
			Vec3	   correctionA = inCorrections[edge.mLinkA], correctionB = inCorrections[edge.mLinkB];
			const Vec3 anchorA = AddOffset(linkA.GetPosition(), armA, correctionA);
			const Vec3 anchorB = AddOffset(linkB.GetPosition(), armB, correctionB);
			WriteColumn(ioResult.mResidual, 1, row, 0, (anchorA - anchorB) + (correctionA - correctionB));
		}
		const auto &a = ioResult.mLinkJacobians;
		for (std::size_t k = 0; k < mColumns; ++k)
		{
			const Vec3 wa = ReadColumn(a, mColumns, 6 * edge.mLinkA + 3, k);
			const Vec3 wb = ReadColumn(a, mColumns, 6 * edge.mLinkB + 3, k);
			if (edge.mKind != ClosureKind::Orientation)
			{
				const Vec3 va = ReadColumn(a, mColumns, 6 * edge.mLinkA, k) + wa.Cross(armA);
				const Vec3 vb = ReadColumn(a, mColumns, 6 * edge.mLinkB, k) + wb.Cross(armB);
				WriteColumn(ioResult.mConstraintJacobian, mColumns, row, k, va - vb);
			}
			if (log)
				WriteColumn(ioResult.mConstraintJacobian, mColumns, orientationRow, k, log->Differentiate(inverseB.Rotate(wa - wb)));
		}
	}

	std::size_t				   mCount, mRoot;
	Transform				   mReference;
	bool					   mFloating;
	std::size_t				   mColumns, mRows = 0, mLinkEntries, mConstraintEntries;
	std::vector<CompiledJoint> mJoints;
	std::vector<std::size_t>   mOrder;
	std::vector<ClosureEdge>   mClosures;
	std::vector<ClosureRows>   mClosureRows;
};

class CpuProvider final : public MultibodyKinematicsProvider
{
  public:
	std::unique_ptr<const CompiledMultibody> Build(const MultibodyDescription &inDescription) const override
	{
		return std::make_unique<CpuMultibody>(inDescription);
	}
};
} // namespace

const CapabilitySlot<MultibodyKinematicsProvider> &MultibodyKinematicsSlot()
{
	static const CapabilitySlot<MultibodyKinematicsProvider> slot("multibody.kinematics");
	return slot;
}

CapabilityRegistration CpuMultibodyKinematicsPlugin()
{
	return MultibodyKinematicsSlot().Factory("hibiki.cpu_multibody_kinematics", []
											 { return std::make_unique<CpuProvider>(); });
}
} // namespace HibikiPhysics
