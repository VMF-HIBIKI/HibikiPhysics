#include <HibikiPhysics/SceneFormatAdapter.h>
#include "ImportDiagnostics.h"
#include "XmlSubsetReader.h"

#include <algorithm>
#include <charconv>
#include <cmath>

namespace HibikiPhysics
{
namespace
{
using detail::XmlAttribute;
using detail::XmlEvent;
enum class Tag
{
	Document,
	Robot,
	Link,
	Joint,
	Inertial,
	Mass,
	Inertia,
	Collision,
	Visual,
	Origin,
	Geometry,
	Box,
	Sphere,
	Cylinder,
	Parent,
	Child,
	Axis,
	Limit,
	Material,
	Ignored
};
constexpr unsigned Bit(Tag t)
{
	return 1U << static_cast<unsigned>(t);
}
struct Element
{
	Tag				 tag;
	std::string_view name;
	unsigned		 parents;
	std::string_view attributes;
	bool			 repeats = false;
};
constexpr std::array schema{
	Element{Tag::Robot, "robot", Bit(Tag::Document), "name version"},
	Element{Tag::Link, "link", Bit(Tag::Robot), "name", true},
	Element{Tag::Joint, "joint", Bit(Tag::Robot), "name type", true},
	Element{Tag::Inertial, "inertial", Bit(Tag::Link), ""},
	Element{Tag::Mass, "mass", Bit(Tag::Inertial), "value"},
	Element{Tag::Inertia, "inertia", Bit(Tag::Inertial), "ixx ixy ixz iyy iyz izz"},
	Element{Tag::Collision, "collision", Bit(Tag::Link), "name", true},
	Element{Tag::Visual, "visual", Bit(Tag::Link), "name", true},
	Element{Tag::Origin, "origin", Bit(Tag::Collision) | Bit(Tag::Visual) | Bit(Tag::Inertial) | Bit(Tag::Joint), "xyz rpy"},
	Element{Tag::Geometry, "geometry", Bit(Tag::Collision) | Bit(Tag::Visual), ""},
	Element{Tag::Box, "box", Bit(Tag::Geometry), "size"},
	Element{Tag::Sphere, "sphere", Bit(Tag::Geometry), "radius"},
	Element{Tag::Cylinder, "cylinder", Bit(Tag::Geometry), "radius length"},
	Element{Tag::Parent, "parent", Bit(Tag::Joint), "link"},
	Element{Tag::Child, "child", Bit(Tag::Joint), "link"},
	Element{Tag::Axis, "axis", Bit(Tag::Joint), "xyz"},
	Element{Tag::Limit, "limit", Bit(Tag::Joint), "lower upper effort velocity"},
	Element{Tag::Material, "material", Bit(Tag::Robot) | Bit(Tag::Visual), "", true}};

bool Allows(std::string_view names, std::string_view name)
{
	while (!names.empty())
	{
		const auto end = names.find(' ');
		if (names.substr(0, end) == name)
			return true;
		if (end == names.npos)
			break;
		names.remove_prefix(end + 1);
	}
	return false;
}

template <std::size_t N>
std::optional<std::array<double, N>> ParseNumbers(std::string_view text)
{
	std::array<double, N> values{};
	auto				  space = [&]
	{ while (!text.empty() && detail::XmlSpace(text.front())) text.remove_prefix(1); };
	for (auto &value : values)
	{
		space();
		if (text.starts_with('+'))
		{
			text.remove_prefix(1);
			if (text.starts_with('-') || text.starts_with('+'))
				return {};
		}
		if (text.empty())
			return {};
		const auto end = text.data() + text.size();
		const auto [ptr, ec] = std::from_chars(text.data(), end, value, std::chars_format::general);
		if (ec != std::errc{} || !std::isfinite(value) || (ptr != end && !detail::XmlSpace(*ptr)))
			return {};
		text.remove_prefix(static_cast<std::size_t>(ptr - text.data()));
	}
	space();
	if (!text.empty())
		return {};
	return values;
}

class Decoder
{
  public:
	SceneDecodeResult Run(std::string_view text)
	{
		try
		{
			detail::XmlSubsetReader reader(text);
			while (true)
			{
				auto event = reader.Next(mAppearance);
				if (event.mKind == XmlEvent::Kind::Eof)
					break;
				if (event.mKind == XmlEvent::Kind::Start)
					Start(event);
				else
					End(event);
			}
		}
		catch (const detail::XmlFailure &e)
		{
			try
			{
				detail::AppendDiagnostic(mResult.mDiagnostics, e.mDiagnostic);
			}
			catch (const detail::DiagnosticLimit &)
			{
			}
		}
		catch (const detail::DiagnosticLimit &)
		{
		}
		detail::OrderDiagnostics(mResult.mDiagnostics);
		mResult.mAssetName = mDraft.mName;
		if (std::ranges::none_of(mResult.mDiagnostics, [](const ImportDiagnostic &e)
								 { return e.mSeverity == ImportSeverity::Error; }))
			mResult.mDraft = std::move(mDraft);
		return std::move(mResult);
	}

  private:
	struct Frame
	{
		Tag		 tag;
		unsigned seen = 0;
	};
	std::vector<Frame> mFrames{{Tag::Document}};
	SceneDraft		   mDraft;
	SceneDecodeResult  mResult;
	bool			   mAppearance = false;
	bool			   mVisual = false;
	SceneGeometry	  &Geometry()
	{
		auto &link = mDraft.mLinks.back();
		return mVisual ? link.mVisuals.back() : link.mCollisions.back();
	}
	void Error(ImportCode code, const SourceLocation &loc, std::string message)
	{
		detail::AppendDiagnostic(mResult.mDiagnostics, {code, ImportSeverity::Error, loc, std::move(message), "Rejected asset", {}});
	}
	void Warn(ImportCode code, const SourceLocation &loc, std::string message, std::string action)
	{
		detail::AppendDiagnostic(mResult.mDiagnostics, {code, ImportSeverity::Warning, loc, std::move(message), std::move(action), {}});
	}
	const XmlAttribute *Attribute(const XmlEvent &event, std::string_view key, bool required)
	{
		auto it = std::ranges::find(event.mAttributes, key, &XmlAttribute::mName);
		if (it != event.mAttributes.end())
			return &*it;
		if (required)
		{
			auto loc = event.mLocation;
			loc.mAttribute = key;
			loc.mPath += "/@" + loc.mAttribute;
			Error(ImportCode::MissingField, loc, "Missing attribute '" + std::string(key) + "'");
		}
		return nullptr;
	}
	void ReadName(const XmlEvent &event, std::string_view key, std::string &out, SourceLocation &loc)
	{
		loc = event.mLocation;
		if (const auto *attr = Attribute(event, key, true))
		{
			out = attr->mValue;
			loc = attr->mLocation;
			loc.mName = out;
			if (out.empty() || detail::XmlSpace(out.front()) || detail::XmlSpace(out.back()))
				Error(ImportCode::InvalidName, loc, "Expected a nonempty name without surrounding whitespace");
		}
	}
	template <std::size_t N>
	std::optional<std::array<double, N>> Numbers(const XmlEvent &event, std::string_view key, bool required = true)
	{
		if (const auto *attr = Attribute(event, key, required))
		{
			auto result = ParseNumbers<N>(attr->mValue);
			if (!result)
				Error(ImportCode::InvalidNumber, attr->mLocation, "Expected " + std::to_string(N) + " finite decimal component(s) in '" + std::string(key) + "'");
			return result;
		}
		return {};
	}
	std::optional<double> Scalar(const XmlEvent &event, std::string_view key, bool required = true)
	{
		if (auto values = Numbers<1>(event, key, required))
			return (*values)[0];
		return {};
	}
	Vec3 Vector(const XmlEvent &event, std::string_view key, bool required)
	{
		if (auto values = Numbers<3>(event, key, required))
			return {(*values)[0], (*values)[1], (*values)[2]};
		return {};
	}
	void Start(const XmlEvent &event)
	{
		auto &parent = mFrames.back();
		if (parent.tag == Tag::Ignored || mAppearance)
		{
			mFrames.push_back({Tag::Ignored});
			return;
		}
		const auto it = std::ranges::find(schema, event.mName, &Element::name);
		if (it == schema.end() || !(it->parents & Bit(parent.tag)))
		{
			Error(ImportCode::UnsupportedElement, event.mLocation, "Unsupported element at " + event.mLocation.mPath);
			mFrames.push_back({Tag::Ignored});
			return;
		}
		const auto		   tag = it->tag;
		constexpr unsigned shapes = Bit(Tag::Box) | Bit(Tag::Sphere) | Bit(Tag::Cylinder);
		if (!it->repeats && (parent.seen & (parent.tag == Tag::Geometry ? shapes : Bit(tag))))
		{
			Error(ImportCode::DuplicateField, event.mLocation, "Unexpected second " + std::string(parent.tag == Tag::Geometry ? "shape" : it->name));
			mFrames.push_back({Tag::Ignored});
			return;
		}
		parent.seen |= Bit(tag);
		if (tag == Tag::Material)
			mAppearance = true;
		else
		{
			for (const auto &attr : event.mAttributes)
				if (!Allows(it->attributes, attr.mName))
					Error(ImportCode::UnsupportedAttribute, attr.mLocation, "Unsupported attribute '" + attr.mLocation.mAttribute + "'");
			Read(tag, parent.tag, event);
		}
		mFrames.push_back({tag});
	}
	void Read(Tag tag, Tag parent, const XmlEvent &event)
	{
		switch (tag)
		{
		case Tag::Robot:
			ReadName(event, "name", mDraft.mName, mDraft.mLocation);
			if (auto version = Attribute(event, "version", false); version && version->mValue != "1.0")
				Error(ImportCode::UnsupportedVersion, version->mLocation, "Unsupported robot version '" + version->mValue + "'");
			break;
		case Tag::Link:
		{
			auto &link = mDraft.mLinks.emplace_back();
			ReadName(event, "name", link.mName, link.mLocation);
			break;
		}
		case Tag::Joint:
		{
			auto &joint = mDraft.mJoints.emplace_back();
			ReadName(event, "name", joint.mName, joint.mLocation);
			if (auto type = Attribute(event, "type", true))
			{
				if (type->mValue == "revolute")
					joint.mType = SceneJointType::Revolute;
				else if (type->mValue == "prismatic")
					joint.mType = SceneJointType::Prismatic;
				else if (type->mValue != "fixed")
					Error(ImportCode::UnsupportedJointType, type->mLocation, "Unsupported joint type '" + type->mValue + "'");
			}
			break;
		}
		case Tag::Parent:
		case Tag::Child:
		{
			auto &joint = mDraft.mJoints.back();
			ReadName(event, "link", tag == Tag::Parent ? joint.mParent : joint.mChild, tag == Tag::Parent ? joint.mParentLocation : joint.mChildLocation);
			break;
		}
		case Tag::Axis:
		{
			auto &joint = mDraft.mJoints.back();
			joint.mAxis = Vector(event, "xyz", true);
			auto attr = Attribute(event, "xyz", false);
			joint.mAxisLocation = attr ? attr->mLocation : event.mLocation;
			break;
		}
		case Tag::Limit:
		{
			auto &joint = mDraft.mJoints.back();
			auto &limits = joint.mLimits.emplace();
			joint.mLimitLocation = event.mLocation;
			limits.mLower = Scalar(event, "lower").value_or(0);
			limits.mUpper = Scalar(event, "upper").value_or(0);
			limits.mEffort = Scalar(event, "effort", false);
			limits.mVelocity = Scalar(event, "velocity", false);
			break;
		}
		case Tag::Visual:
		case Tag::Collision:
		{
			mVisual = tag == Tag::Visual;
			auto &link = mDraft.mLinks.back();
			auto &geometry = (mVisual ? link.mVisuals : link.mCollisions).emplace_back();
			auto &loc = (mVisual ? link.mVisualLocations : link.mCollisionLocations).emplace_back(event.mLocation);
			if (auto attr = Attribute(event, "name", false))
			{
				geometry.mName = attr->mValue;
				loc = attr->mLocation;
				loc.mName = attr->mValue;
			}
			break;
		}
		case Tag::Origin:
		{
			const auto		xyz = Vector(event, "xyz", false);
			const auto		rpy = Vector(event, "rpy", false);
			const auto		rotation = Quat::FromAxisAngle({0, 0, 1}, rpy.mZ) * Quat::FromAxisAngle({0, 1, 0}, rpy.mY) * Quat::FromAxisAngle({1, 0, 0}, rpy.mX);
			const Transform transform(xyz, rotation);
			if (parent == Tag::Joint)
				mDraft.mJoints.back().mParentFromJoint = transform;
			else if (parent == Tag::Inertial)
				mDraft.mLinks.back().mInertial->mLinkFromInertial = transform;
			else
				Geometry().mLinkFromShape = transform;
			break;
		}
		case Tag::Inertial:
			mDraft.mLinks.back().mInertial.emplace();
			break;
		case Tag::Mass:
		{
			auto &link = mDraft.mLinks.back();
			link.mInertial->mMass = Scalar(event, "value").value_or(0);
			auto attr = Attribute(event, "value", false);
			link.mMassLocation = attr ? attr->mLocation : event.mLocation;
			break;
		}
		case Tag::Inertia:
		{
			auto &link = mDraft.mLinks.back();
			auto &i = *link.mInertial;
			link.mTensorLocation = event.mLocation;
			i.mIxx = Scalar(event, "ixx").value_or(0);
			i.mIxy = Scalar(event, "ixy").value_or(0);
			i.mIxz = Scalar(event, "ixz").value_or(0);
			i.mIyy = Scalar(event, "iyy").value_or(0);
			i.mIyz = Scalar(event, "iyz").value_or(0);
			i.mIzz = Scalar(event, "izz").value_or(0);
			break;
		}
		case Tag::Sphere:
		case Tag::Box:
		case Tag::Cylinder:
			ReadShape(tag, event);
			break;
		default:
			break;
		}
	}
	void ReadShape(Tag tag, const XmlEvent &event)
	{
		try
		{
			if (tag == Tag::Box)
			{
				if (auto full = Numbers<3>(event, "size"))
					Geometry().mShape = Box({(*full)[0] / 2, (*full)[1] / 2, (*full)[2] / 2});
			}
			else
			{
				auto radius = Scalar(event, "radius");
				if (tag == Tag::Cylinder)
				{
					auto length = Scalar(event, "length");
					if (radius && length)
						Geometry().mShape = Cylinder(*radius, *length / 2);
				}
				else if (radius)
					Geometry().mShape = Sphere(*radius);
			}
		}
		catch (const std::invalid_argument &e)
		{
			Error(ImportCode::InvalidGeometry, event.mLocation, e.what());
		}
	}
	void End(const XmlEvent &event)
	{
		const auto frame = mFrames.back();
		mFrames.pop_back();
		auto require = [&](Tag tag, std::string_view name)
		{
			if (!(frame.seen & Bit(tag)))
				Error(ImportCode::MissingField, event.mLocation, "Missing child element '" + std::string(name) + "'");
		};
		switch (frame.tag)
		{
		case Tag::Inertial:
			require(Tag::Mass, "mass");
			require(Tag::Inertia, "inertia");
			break;
		case Tag::Visual:
		case Tag::Collision:
			require(Tag::Geometry, "geometry");
			break;
		case Tag::Geometry:
			if (frame.seen == 0)
				Error(ImportCode::MissingField, event.mLocation, "Missing geometric shape");
			break;
		case Tag::Joint:
			require(Tag::Parent, "parent");
			require(Tag::Child, "child");
			if (mDraft.mJoints.back().mType != SceneJointType::Fixed && !(frame.seen & Bit(Tag::Limit)))
				Warn(ImportCode::MissingJointLimit, event.mLocation, "Moving joint has no limit element", "Kept limits unspecified");
			break;
		case Tag::Material:
			mAppearance = false;
			Warn(ImportCode::SkippedAppearance, event.mLocation, "Material appearance is outside the subset", "Skipped material subtree");
			break;
		default:
			break;
		}
	}
};

class UrdfSubsetAdapter final : public SceneFormatAdapter
{
  public:
	SceneAdapterInfo GetInfo() const override
	{
		return {"1.0", "1", "URDF 1.0 tree with SI inertials, fixed/revolute/prismatic joints and box/sphere/cylinder geometry; full lengths converted to half lengths, fixed-axis RPY to unit rotations, joint axes normalized",
				"Skip material appearance; warn on missing moving-joint limits; reject unknown fields"};
	}
	SceneDecodeResult Decode(const SceneImportSource &inSource) const override { return Decoder().Run(inSource.mText); }
};
} // namespace
CapabilityRegistration UrdfSubsetAdapterPlugin()
{
	return SceneFormatAdapterSlot("urdf").Factory("hibiki.urdf.subset", []
												  { return std::make_unique<UrdfSubsetAdapter>(); });
}
} // namespace HibikiPhysics
