#include <HibikiPhysics/IntermediateScene.h>

#include "ImportDiagnostics.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace HibikiPhysics
{
bool SceneImportReport::HasErrors() const
{
	return std::ranges::any_of(mDiagnostics, [](const ImportDiagnostic &entry)
							   { return entry.mSeverity == ImportSeverity::Error; });
}
namespace
{
bool ValidName(std::string_view name)
{
	return !name.empty() && !detail::XmlSpace(name.front()) && !detail::XmlSpace(name.back());
}

bool ValidTensor(const SceneInertial &inertia)
{
	const std::array components{inertia.mIxx, inertia.mIxy, inertia.mIxz, inertia.mIyy, inertia.mIyz, inertia.mIzz};
	double			 scale = 0;
	for (double value : components)
	{
		if (!std::isfinite(value))
			return false;
		scale = std::max(scale, std::abs(value));
	}
	if (scale == 0)
		return true;
	// A realizable inertia has a positive semidefinite second moment C = tr(I)/2 - I.
	const double	 xx = inertia.mIxx / scale, yy = inertia.mIyy / scale, zz = inertia.mIzz / scale;
	const double	 halfTrace = (xx + yy + zz) / 2;
	const double	 a = halfTrace - xx, b = halfTrace - yy, c = halfTrace - zz;
	const double	 d = -inertia.mIxy / scale, e = -inertia.mIxz / scale, f = -inertia.mIyz / scale;
	constexpr double tolerance = -64 * std::numeric_limits<double>::epsilon();
	return a >= tolerance && b >= tolerance && c >= tolerance &&
		   a * b - d * d >= tolerance && a * c - e * e >= tolerance && b * c - f * f >= tolerance &&
		   a * (b * c - f * f) - d * (d * c - e * f) + e * (d * f - e * b) >= tolerance;
}

std::optional<Vec3> Normalize(Vec3 axis)
{
	if (!std::isfinite(axis.mX) || !std::isfinite(axis.mY) || !std::isfinite(axis.mZ))
		return {};
	const double scale = std::max({std::abs(axis.mX), std::abs(axis.mY), std::abs(axis.mZ)});
	if (scale == 0)
		return {};
	const Vec3 scaled{axis.mX / scale, axis.mY / scale, axis.mZ / scale};
	return scaled * (1 / std::hypot(scaled.mX, scaled.mY, scaled.mZ));
}

class Validator
{
  public:
	Validator(const SceneDraft &draft, SceneImportReport &report) : mDraft(draft), mReport(report) {}
	void Run(std::vector<SceneJoint> &joints, std::size_t &root)
	{
		if (!ValidName(mDraft.mName))
			Error(ImportCode::InvalidName, mDraft.mLocation, "/asset", "Expected a nonempty asset name without surrounding whitespace");
		Names links, jointNames;
		bool  graphValid = true;
		for (std::size_t i = 0; i < mDraft.mLinks.size(); ++i)
		{
			const auto &link = mDraft.mLinks[i];
			auto		path = "/asset/link[" + std::to_string(i + 1) + "]";
			if (!Register(links, mDraft.mLinks, i, "/asset/link"))
				graphValid = false;
			if (link.mInertial)
			{
				const auto &inertia = *link.mInertial;
				if (!std::isfinite(inertia.mMass) || inertia.mMass <= 0)
					Error(ImportCode::InvalidInertia, link.mMassLocation, path + "/inertial/mass", "Mass must be finite and positive");
				if (!ValidTensor(inertia))
					Error(ImportCode::InvalidInertia, link.mTensorLocation, path + "/inertial/inertia", "Unrealizable centre-of-mass tensor");
			}
			CheckGeometries(link.mCollisions, link.mCollisionLocations, path + "/collision");
			CheckGeometries(link.mVisuals, link.mVisualLocations, path + "/visual");
		}
		std::vector<std::vector<std::size_t>> outgoing(mDraft.mLinks.size());
		std::vector<bool>					  hasParent(mDraft.mLinks.size());
		for (std::size_t i = 0; i < mDraft.mJoints.size(); ++i)
		{
			const auto &joint = mDraft.mJoints[i];
			const auto	path = "/asset/joint[" + std::to_string(i + 1) + "]";
			Register(jointNames, mDraft.mJoints, i, "/asset/joint");
			auto &frozen = joints.emplace_back(SceneJoint{joint, 0, 0});
			CheckProperties(joint, frozen, path);
			auto parent = links.find(joint.mParent), child = links.find(joint.mChild);
			if (parent == links.end())
				Error(ImportCode::UnknownLink, joint.mParentLocation, path + "/parent", "Unknown parent link '" + joint.mParent + "' in joint '" + joint.mName + "'");
			if (child == links.end())
				Error(ImportCode::UnknownLink, joint.mChildLocation, path + "/child", "Unknown child link '" + joint.mChild + "' in joint '" + joint.mName + "'");
			if (parent == links.end() || child == links.end())
			{
				graphValid = false;
				continue;
			}
			frozen.mParent = parent->second;
			frozen.mChild = child->second;
			if (frozen.mParent == frozen.mChild)
			{
				Error(ImportCode::SelfJoint, joint.mChildLocation, path + "/child", "Joint connects a link to itself");
				graphValid = false;
			}
			else if (hasParent[frozen.mChild])
			{
				Error(ImportCode::MultipleParents, joint.mChildLocation, path + "/child", "Child already has an incoming joint");
				graphValid = false;
			}
			hasParent[frozen.mChild] = true;
			outgoing[frozen.mParent].push_back(i);
		}
		if (graphValid)
			CheckTree(joints, outgoing, hasParent, root);
	}

  private:
	using Names = std::unordered_map<std::string_view, std::size_t>;
	const SceneDraft  &mDraft;
	SceneImportReport &mReport;

	SourceLocation Located(SourceLocation loc, const std::string &fallback) const
	{
		if (loc.mPath.empty())
			loc.mPath = fallback;
		if (loc.mSourceId.empty())
			loc.mSourceId = mReport.mProvenance.mSourceId;
		return loc;
	}
	void Error(ImportCode code, const SourceLocation &loc, const std::string &path, std::string message, std::optional<SourceLocation> first = {})
	{
		detail::AppendDiagnostic(mReport.mDiagnostics, {code, ImportSeverity::Error, Located(loc, path), std::move(message), "Rejected asset", std::move(first)});
	}
	template <class Record>
	bool Register(Names &names, const std::vector<Record> &records, std::size_t index, const std::string &prefix)
	{
		const auto &name = records[index].mName;
		const auto &loc = records[index].mLocation;
		auto		path = [&](std::size_t i)
		{ return prefix + "[" + std::to_string(i + 1) + "]"; };
		if (!ValidName(name))
		{
			Error(ImportCode::InvalidName, loc, path(index), "Invalid name '" + name + "'");
			return false;
		}
		auto [it, inserted] = names.emplace(name, index);
		if (!inserted)
		{
			const auto first = it->second;
			Error(ImportCode::DuplicateName, loc, path(index), "Duplicate name '" + name + "'", Located(records[first].mLocation, path(first)));
		}
		return inserted;
	}
	void CheckGeometries(const std::vector<SceneGeometry> &geometries, const std::vector<SourceLocation> &locations, const std::string &path)
	{
		Names	   seen;
		const auto loc = [&](std::size_t i)
		{ return Located(i < locations.size() ? locations[i] : SourceLocation{}, path + "[" + std::to_string(i + 1) + "]"); };
		for (std::size_t i = 0; i < geometries.size(); ++i)
		{
			if (geometries[i].mShape.valueless_by_exception())
				Error(ImportCode::InvalidGeometry, loc(i), path, "Geometry has no shape");
			const auto &name = geometries[i].mName;
			if (!name)
				continue;
			if (!ValidName(*name))
				Error(ImportCode::InvalidName, loc(i), path, "Invalid geometry name");
			else if (auto [it, inserted] = seen.emplace(*name, i); !inserted)
				Error(ImportCode::DuplicateName, loc(i), path, "Duplicate geometry name '" + *name + "'", loc(it->second));
		}
	}
	void CheckProperties(const SceneJointDraft &joint, SceneJoint &frozen, const std::string &path)
	{
		if (joint.mType == SceneJointType::Fixed)
		{
			if (joint.mAxis)
				Error(ImportCode::InvalidAxis, joint.mAxisLocation, path + "/axis", "Fixed joint cannot have an axis");
			if (joint.mLimits)
				Error(ImportCode::InvalidLimits, joint.mLimitLocation, path + "/limit", "Fixed joint cannot have limits");
			return;
		}
		if (joint.mType != SceneJointType::Revolute && joint.mType != SceneJointType::Prismatic)
			Error(ImportCode::UnsupportedJointType, joint.mLocation, path, "Unknown joint type");
		frozen.mAxis = Normalize(joint.mAxis.value_or(Vec3{1, 0, 0}));
		if (!frozen.mAxis)
			Error(ImportCode::InvalidAxis, joint.mAxisLocation, path + "/axis", "Expected a finite nonzero axis");
		if (joint.mLimits)
		{
			const auto &limits = *joint.mLimits;
			auto		validMax = [](std::optional<double> v)
			{ return !v || (std::isfinite(*v) && *v >= 0); };
			if (!std::isfinite(limits.mLower) || !std::isfinite(limits.mUpper) || limits.mLower > limits.mUpper ||
				!validMax(limits.mEffort) || !validMax(limits.mVelocity))
				Error(ImportCode::InvalidLimits, joint.mLimitLocation, path + "/limit", "Expected ordered finite limits and nonnegative finite maxima");
		}
	}
	void CheckTree(const std::vector<SceneJoint> &joints, const std::vector<std::vector<std::size_t>> &outgoing, const std::vector<bool> &hasParent, std::size_t &root)
	{
		enum class Visit
		{
			Unseen,
			Active,
			Done
		};
		struct Frame
		{
			std::size_t link, nextEdge;
		};
		std::vector<Visit> visit(outgoing.size());
		std::vector<bool>  backEdges(joints.size());
		std::vector<Frame> stack;
		auto			   walk = [&](std::size_t start)
		{
			std::size_t count = 1;
			stack.push_back({start, 0});
			visit[start] = Visit::Active;
			while (!stack.empty())
			{
				auto &frame = stack.back();
				if (frame.nextEdge == outgoing[frame.link].size())
				{
					visit[frame.link] = Visit::Done;
					stack.pop_back();
					continue;
				}
				const auto edge = outgoing[frame.link][frame.nextEdge++];
				const auto child = joints[edge].mChild;
				if (visit[child] == Visit::Active)
					backEdges[edge] = true;
				else if (visit[child] == Visit::Unseen)
				{
					visit[child] = Visit::Active;
					stack.push_back({child, 0});
					++count;
				}
			}
			return count;
		};
		auto firstRoot = std::find(hasParent.begin(), hasParent.end(), false);
		root = static_cast<std::size_t>(firstRoot - hasParent.begin());
		const auto reachable = root < outgoing.size() ? walk(root) : 0;
		for (std::size_t i = 0; i < outgoing.size(); ++i)
			if (visit[i] == Visit::Unseen)
				walk(i);
		bool cycle = false;
		for (std::size_t i = 0; i < joints.size(); ++i)
			if (backEdges[i])
			{
				Error(ImportCode::Cycle, mDraft.mJoints[i].mLocation, "/asset/joint[" + std::to_string(i + 1) + "]", "Joint closes a cycle");
				cycle = true;
			}
		if (!cycle && (outgoing.empty() || reachable != outgoing.size()))
			Error(ImportCode::DisconnectedTree, mDraft.mLocation, "/asset", "Expected a nonempty connected tree with one root");
	}
};
} // namespace

SceneImportResult ValidateScene(const SceneDraft &inDraft, const SceneProvenance &inProvenance)
{
	SceneImportResult result;
	result.mReport.mProvenance = inProvenance;
	result.mReport.mProvenance.mAssetName = inDraft.mName;
	IntermediateScene scene;
	try
	{
		Validator(inDraft, result.mReport).Run(scene.mJoints, scene.mRoot);
	}
	catch (const detail::DiagnosticLimit &)
	{
	}
	detail::OrderDiagnostics(result.mReport.mDiagnostics);
	if (!result.mReport.HasErrors())
	{
		// Copy all mutable draft storage, including nested geometry and endpoint names.
		scene.mLinks.assign(inDraft.mLinks.begin(), inDraft.mLinks.end());
		scene.mProvenance = result.mReport.mProvenance;
		result.mScene = std::move(scene);
	}
	return result;
}
} // namespace HibikiPhysics
