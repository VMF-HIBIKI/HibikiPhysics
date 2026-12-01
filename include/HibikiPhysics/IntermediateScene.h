#pragma once

#include <HibikiPhysics/AnalyticShapes.h>
#include <HibikiPhysics/Math.h>

#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace HibikiPhysics
{
using SceneShape = std::variant<Sphere, Box, Cylinder, Plane, HalfSpace>;
struct SceneGeometry
{
	std::optional<std::string> mName;
	Transform				   mLinkFromShape;
	SceneShape				   mShape = Plane{};
};

// The tensor is about the centre of mass, expressed in inertial-frame axes, in kg m^2.
struct SceneInertial
{
	double	  mMass = 0;
	Transform mLinkFromInertial;
	double	  mIxx = 0, mIxy = 0, mIxz = 0, mIyy = 0, mIyz = 0, mIzz = 0;
};
struct SceneLink
{
	std::string					 mName;
	std::optional<SceneInertial> mInertial;
	std::vector<SceneGeometry>	 mCollisions, mVisuals;
};
enum class SceneJointType
{
	Fixed,
	Revolute,
	Prismatic
};
struct SceneJointLimits
{
	// Revolute: radians, N m, rad/s. Prismatic: metres, N, m/s.
	double				  mLower = 0, mUpper = 0;
	std::optional<double> mEffort, mVelocity;
};
// At zero displacement the joint frame coincides with the child link frame.
struct SceneJointProperties
{
	std::string						mName;
	SceneJointType					mType = SceneJointType::Fixed;
	Transform						mParentFromJoint;
	std::optional<Vec3>				mAxis; // Unit direction in joint axes in the frozen scene.
	std::optional<SceneJointLimits> mLimits;
};
struct SceneJoint : SceneJointProperties
{
	std::size_t mParent, mChild;
};

struct SceneProvenance
{
	std::string mFormat = "native", mSourceId, mAssetName, mAdapterId, mAdapterVersion, mSubsetVersion, mSubsetDescription, mOptions, mSlot;
	bool		mReplaced = false;
};
// Offsets and the exclusive end are in original bytes. Line and byte column start at one.
struct SourceLocation
{
	std::string				   mSourceId, mPath, mName, mAttribute;
	std::optional<std::size_t> mOffset, mLine, mColumn, mEndOffset;
};
enum class ImportSeverity
{
	Warning,
	Error
};
enum class ImportCode
{
	MalformedXml,
	UnsupportedXmlFeature,
	ResourceLimit,
	UnsupportedElement,
	UnsupportedAttribute,
	UnsupportedJointType,
	UnsupportedVersion,
	MissingField,
	DuplicateField,
	InvalidName,
	InvalidNumber,
	InvalidGeometry,
	InvalidInertia,
	InvalidAxis,
	InvalidLimits,
	DuplicateName,
	UnknownLink,
	SelfJoint,
	MultipleParents,
	Cycle,
	DisconnectedTree,
	UnavailableAdapter,
	InvalidDraft,
	MissingJointLimit,
	SkippedAppearance,
	DiagnosticLimitReached
};
struct ImportDiagnostic
{
	ImportCode					  mCode;
	ImportSeverity				  mSeverity;
	SourceLocation				  mLocation;
	std::string					  mMessage, mAction;
	std::optional<SourceLocation> mFirstDefinition;
};
struct SceneImportReport
{
	SceneProvenance				  mProvenance;
	std::vector<ImportDiagnostic> mDiagnostics;
	[[nodiscard]] bool			  HasErrors() const;
};

// Source locations are optional metadata. Native builders can leave them empty.
struct SceneLinkDraft : SceneLink
{
	SourceLocation				mLocation, mMassLocation, mTensorLocation;
	std::vector<SourceLocation> mCollisionLocations, mVisualLocations;
};
struct SceneJointDraft : SceneJointProperties
{
	std::string	   mParent, mChild;
	SourceLocation mLocation, mParentLocation, mChildLocation, mAxisLocation, mLimitLocation;
};
struct SceneDraft
{
	std::string					 mName;
	std::vector<SceneLinkDraft>	 mLinks;
	std::vector<SceneJointDraft> mJoints;
	SourceLocation				 mLocation;
};
// ValidateScene resolves named endpoints in declaration order. Only a connected
// single-root tree with valid physical data can be published.
struct SceneImportResult;
class IntermediateScene
{
  public:
	[[nodiscard]] std::span<const SceneLink>  GetLinks() const noexcept { return mLinks; }
	[[nodiscard]] std::span<const SceneJoint> GetJoints() const noexcept { return mJoints; }
	[[nodiscard]] std::size_t				  GetRoot() const noexcept { return mRoot; }
	[[nodiscard]] const SceneProvenance		 &GetProvenance() const noexcept { return mProvenance; }

  private:
	friend SceneImportResult ValidateScene(const SceneDraft &, const SceneProvenance &);
	IntermediateScene() = default;
	std::vector<SceneLink>	mLinks;
	std::vector<SceneJoint> mJoints;
	std::size_t				mRoot = 0;
	SceneProvenance			mProvenance;
};
struct SceneImportResult
{
	SceneImportReport				 mReport;
	std::optional<IntermediateScene> mScene;
};
[[nodiscard]] SceneImportResult ValidateScene(const SceneDraft &inDraft, const SceneProvenance &inProvenance = {});
} // namespace HibikiPhysics
