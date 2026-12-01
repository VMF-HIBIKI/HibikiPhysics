#include <HibikiPhysics/Visualization.h>
#include <algorithm>
#include <cmath>
#include <ios>
#include <string_view>
#include <unordered_set>

namespace HibikiPhysics
{
namespace
{
using Keys = std::unordered_set<std::string_view>;

// Decode only the scalar range. The minimum for each length excludes overlong sequences.
bool ValidUtf8(std::string_view inText)
{
	for (std::size_t i = 0; i < inText.size();)
	{
		const auto lead = static_cast<unsigned char>(inText[i++]);
		if (lead < 0x80)
			continue;
		if (lead < 0xc2 || lead > 0xf4)
			return false;
		const unsigned tails = lead < 0xe0 ? 1 : (lead < 0xf0 ? 2 : 3);
		if (inText.size() - i < tails)
			return false;
		unsigned scalar = lead & (0x7fU >> (tails + 1));
		for (unsigned j = 0; j < tails; ++j)
		{
			const auto byte = static_cast<unsigned char>(inText[i++]);
			if ((byte & 0xc0U) != 0x80)
				return false;
			scalar = (scalar << 6) | (byte & 0x3fU);
		}
		if ((tails == 2 && scalar < 0x800) || (tails == 3 && scalar < 0x10000) ||
			(scalar >= 0xd800 && scalar <= 0xdfff) || scalar > 0x10ffff)
			return false;
	}
	return true;
}

struct Location
{
	std::optional<WorldIndex> mWorld;
	std::string_view		  mEntityA, mEntityB;

	[[noreturn]] void Invalid(std::string inReason) const
	{
		if (!mEntityA.empty())
			inReason += " (" + std::string(mEntityA) + "/" + std::string(mEntityB) + ")";
		if (mWorld)
			inReason = "world " + std::to_string(*mWorld) + ": " + inReason;
		throw std::invalid_argument(inReason);
	}
};

void Text(std::string_view inValue, const char *inField, const Location &inLocation, bool inAllowEmpty = false)
{
	if ((!inAllowEmpty && inValue.empty()) || !ValidUtf8(inValue))
		inLocation.Invalid(std::string(inField) + " has empty or invalid UTF-8 text");
}

void Unique(Keys &ioSeen, std::string_view inKey, const char *inField, const Location &inLocation = {})
{
	Text(inKey, inField, inLocation);
	if (!ioSeen.insert(inKey).second)
		inLocation.Invalid(std::string("duplicate ") + inField + ": " + std::string(inKey));
}

void Entity(const Keys &inEntities, const std::string &inEntity, const char *inField, const Location &inLocation = {})
{
	if (!inEntities.contains(inEntity))
		inLocation.Invalid(std::string(inField) + " references unknown entity: " + inEntity);
}

bool Finite(Vec3 inValue)
{
	return std::isfinite(inValue.mX) && std::isfinite(inValue.mY) && std::isfinite(inValue.mZ);
}

void CheckTransform(const Transform &inTransform, const std::string &inEntity, const Location &inLocation = {})
{
	const auto rotation = inTransform.GetRotation().ToXYZW();
	if (!Finite(inTransform.GetPosition()) || !std::all_of(rotation.begin(), rotation.end(), [](double v)
														   { return std::isfinite(v); }))
		inLocation.Invalid("nonfinite transform for entity: " + inEntity);
}

void CheckContact(const VisualizationContact &inContact, const Keys &inEntities, WorldIndex inWorld)
{
	const Location inLocation{inWorld, inContact.mEntityA, inContact.mEntityB};
	Entity(inEntities, inContact.mEntityA, "contact.entity_a", inLocation);
	Entity(inEntities, inContact.mEntityB, "contact.entity_b", inLocation);
	if (inContact.mEntityA == inContact.mEntityB)
		inLocation.Invalid("contact endpoints must differ");
	if (!Finite(inContact.mPoint))
		inLocation.Invalid("nonfinite contact.point");
	if (!Finite(inContact.mNormal) || std::abs(inContact.mNormal.Length() - 1) > 1e-12)
		inLocation.Invalid("contact.normal must be a unit vector");
	if (!std::isfinite(inContact.mGap))
		inLocation.Invalid("nonfinite contact.gap");
	if (inContact.mTangentForce)
	{
		const auto force = *inContact.mTangentForce;
		if (!Finite(force))
			inLocation.Invalid("nonfinite contact.tangent_force");
		const auto scale = std::max({1.0, std::abs(force.mX), std::abs(force.mY), std::abs(force.mZ)});
		const Vec3 scaled{force.mX / scale, force.mY / scale, force.mZ / scale};
		if (std::abs(scaled.Dot(inContact.mNormal)) > 1e-12)
			inLocation.Invalid("contact.tangent_force has a normal component");
	}
	if (inContact.mState)
		Text(*inContact.mState, "contact.state", inLocation);
}

void CheckFrame(const VisualizationFrame &inFrame, const Keys &inEntities, const Location &inLocation)
{
	if (!std::isfinite(inFrame.mTime) || inFrame.mTime < 0)
		inLocation.Invalid("time must be finite and nonnegative");
	Keys poses;
	for (const auto &pose : inFrame.mPoses)
	{
		Entity(inEntities, pose.mEntity, "pose.entity", inLocation);
		Unique(poses, pose.mEntity, "pose.entity", inLocation);
		CheckTransform(pose.mWorldFromEntity, pose.mEntity, inLocation);
	}
	if (poses.size() != inEntities.size())
		for (auto entity : inEntities)
			if (!poses.contains(entity))
				inLocation.Invalid("missing pose.entity: " + std::string(entity));
	if (inFrame.mContacts)
		for (const auto &contact : *inFrame.mContacts)
			CheckContact(contact, inEntities, inFrame.mWorld);
	for (const auto &event : inFrame.mEvents)
	{
		const auto &d = event.mDiagnostic;
		if (d.mWorld != inFrame.mWorld || d.mBoundaryTime != inFrame.mTime || d.mAcceptedSteps != inFrame.mAcceptedSteps)
			inLocation.Invalid("event world/time/accepted_steps must match the frame boundary");
		Text(d.mSource, "event.source", inLocation);
		Text(d.mCode, "event.code", inLocation);
		Text(d.mMessage, "event.message", inLocation, true);
		Keys names;
		for (const auto &metric : event.mMetrics)
		{
			Unique(names, metric.mName, "metric.name", inLocation);
			Text(metric.mUnit, "metric.unit", inLocation);
			if (!std::isfinite(metric.mValue))
				inLocation.Invalid("nonfinite metric.value: " + metric.mName);
		}
	}
}
} // namespace

// Views in the index refer to the final, owned scene, including short strings.
struct VisualizationSink::RegisteredScene
{
	VisualizationScene mScene;
	Keys			   mEntities;
	explicit RegisteredScene(const VisualizationScene &inScene) : mScene(inScene)
	{
		for (const auto &entity : mScene.mEntities)
			Unique(mEntities, entity, "scene.entity");
		Keys geometryIds;
		for (const auto &geometry : mScene.mGeometry)
		{
			Unique(geometryIds, geometry.mId, "geometry.id");
			if (geometry.mShape.valueless_by_exception())
				throw std::invalid_argument("geometry.shape has no active alternative: " + geometry.mId);
			Entity(mEntities, geometry.mEntity, "geometry.entity");
			CheckTransform(geometry.mEntityFromGeometry, geometry.mEntity);
		}
	}
};

VisualizationWorldFilter::VisualizationWorldFilter(std::vector<WorldIndex> inWorlds) : mWorlds(std::move(inWorlds))
{
}
VisualizationWorldFilter VisualizationWorldFilter::All()
{
	return VisualizationWorldFilter({});
}
VisualizationWorldFilter VisualizationWorldFilter::Only(std::vector<WorldIndex> inWorlds)
{
	std::sort(inWorlds.begin(), inWorlds.end());
	if (inWorlds.empty() || std::adjacent_find(inWorlds.begin(), inWorlds.end()) != inWorlds.end())
		throw std::invalid_argument("world filter requires a nonempty selection with unique indices");
	return VisualizationWorldFilter(std::move(inWorlds));
}
bool VisualizationWorldFilter::Includes(WorldIndex inWorld) const noexcept
{
	return mWorlds.empty() || std::binary_search(mWorlds.begin(), mWorlds.end(), inWorld);
}

VisualizationSink::VisualizationSink(VisualizationWorldFilter inFilter) : mFilter(std::move(inFilter))
{
}
VisualizationSink::~VisualizationSink() = default;
void VisualizationSink::FailOutput()
{
	mOutputFailed = true;
	throw std::ios_base::failure("visualization write or flush failed");
}
void VisualizationSink::SetScene(const VisualizationScene &inScene)
{
	if (mOutputFailed)
		throw std::ios_base::failure("visualization output previously failed");
	if (mScene)
		throw std::logic_error("visualization scene already registered");
	if (!inScene.mWorldCount)
		throw std::invalid_argument("world_count must be positive");
	if (!mFilter.mWorlds.empty() && mFilter.mWorlds.back() >= inScene.mWorldCount)
		throw std::invalid_argument("world filter index outside scene: " + std::to_string(mFilter.mWorlds.back()));
	auto registered = std::make_unique<RegisteredScene>(inScene);
	OnScene(registered->mScene);
	mScene = std::move(registered);
}
const VisualizationScene &VisualizationSink::GetScene() const
{
	if (!mScene)
		throw std::logic_error("visualization scene required");
	return mScene->mScene;
}
bool VisualizationSink::Submit(const VisualizationFrame &inFrame)
{
	if (mOutputFailed)
		throw std::ios_base::failure("visualization output previously failed");
	const auto	  &scene = GetScene();
	const Location location{inFrame.mWorld, {}, {}};
	if (inFrame.mWorld >= scene.mWorldCount)
		location.Invalid("world index outside scene");
	CheckFrame(inFrame, mScene->mEntities, location);
	if (!mFilter.Includes(inFrame.mWorld))
		return false;
	OnFrame(inFrame);
	return true;
}
const CapabilitySlot<VisualizationSink> &VisualizationSinkSlot()
{
	static const CapabilitySlot<VisualizationSink> slot("hibiki.visualization_sink");
	return slot;
}
} // namespace HibikiPhysics
