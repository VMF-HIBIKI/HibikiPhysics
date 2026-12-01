#include <HibikiPhysics/SceneFormatAdapter.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>

namespace
{
using namespace HibikiPhysics;
using namespace std::string_literals;
using Code = ImportCode;
constexpr std::string_view Source = "memory:fixture";
void					   Check(bool ok, std::string_view what)
{
	if (!ok)
		throw std::runtime_error(std::string(what));
}
void Near(Vec3 a, Vec3 b)
{
	Check((a - b).Length() <= 1e-12, "Vector error exceeds 1e-12");
}
std::string Robot(const std::string &body)
{
	return "<robot name='tree'>" + body + "</robot>";
}
std::string Link(const std::string &name)
{
	return "<link name='" + name + "'/>";
}
std::string Joint(const std::string &name, const std::string &type, const std::string &parent, const std::string &child, const std::string &extra = {})
{
	return "<joint name='" + name + "' type='" + type + "'><parent link='" + parent + "'/><child link='" + child + "'/>" + extra + "</joint>";
}
SceneImportResult Import(std::string_view xml)
{
	return ImportScene({"urdf", Source, xml});
}
IntermediateScene Good(const std::string &xml)
{
	auto r = Import(xml);
	if (!r.mScene)
		throw std::runtime_error(r.mReport.mDiagnostics.empty() ? "Missing scene" : r.mReport.mDiagnostics.front().mMessage);
	Check(!r.mReport.HasErrors(), "Successful result contains errors");
	return std::move(*r.mScene);
}
const ImportDiagnostic &Diagnostic(const SceneImportResult &r, Code code, ImportSeverity severity = ImportSeverity::Error)
{
	const auto it = std::ranges::find(r.mReport.mDiagnostics, code, &ImportDiagnostic::mCode);
	if (it == r.mReport.mDiagnostics.end())
		throw std::runtime_error("Missing diagnostic " + std::to_string(static_cast<int>(code)));
	Check(it->mSeverity == severity && it->mLocation.mSourceId == Source && !it->mMessage.empty() && !it->mAction.empty(), "Incomplete diagnostic");
	return *it;
}
void Bad(const std::string &xml, Code code)
{
	const auto r = Import(xml);
	Check(!r.mScene && r.mReport.HasErrors(), "Invalid scene published");
	const auto &loc = Diagnostic(r, code).mLocation;
	Check(loc.mOffset && loc.mLine && loc.mColumn && *loc.mOffset <= xml.size(), "Missing XML position");
}
const std::string Inertia = "<inertial><inertia ixx='3' ixy='0.1' ixz='-0.2' iyy='4' iyz='0.3' izz='5'/><origin xyz='0 0 -0.5' rpy='0 0 0.5'/><mass value='2'/></inertial>";
const std::string Arm = "<link name='arm'>" + Inertia + "</link>";
const std::string Limits = "<limit lower='-1' upper='2' effort='4' velocity='5'/>";
void			  Pendulum()
{
	const auto s = Good(Robot(Link("base") + Arm + Joint("pivot", "revolute", "base", "arm", Limits)));
	Check(s.GetLinks().size() == 2 && s.GetJoints().size() == 1 && s.GetRoot() == 0, "Single pendulum topology");
	const auto &i = s.GetLinks()[1].mInertial.value();
	Check(i.mMass == 2 && i.mIxx == 3 && i.mIyy == 4 && i.mIzz == 5 && i.mIxy == 0.1 && i.mIxz == -0.2 && i.mIyz == 0.3, "Inertial components");
	Near(i.mLinkFromInertial.GetPosition(), {0, 0, -0.5});
	Near(i.mLinkFromInertial.TransformDirection({1, 0, 0}), {std::cos(0.5), std::sin(0.5), 0});
	Near(s.GetJoints()[0].mAxis.value(), {1, 0, 0});
	const auto chain = Good(Robot(Joint("elbow", "revolute", "arm", "tip", Limits) + Joint("pivot", "revolute", "base", "arm", Limits) + Arm + Link("tip") + Link("base")));
	Check(chain.GetLinks().size() == 3 && chain.GetJoints().size() == 2 && chain.GetRoot() == 2 && chain.GetJoints()[0].mParent == 0 && chain.GetJoints()[0].mChild == 1 && chain.GetJoints()[1].mChild == 0, "Double pendulum or forward references");
}
void Slider()
{
	for (auto axis : {"0 1e308 -1e308", "0 1e-308 -1e-308", "0 3 -3"})
	{
		auto		s = Good(Robot(Link("base") + Link("slide") + Joint("guide", "prismatic", "base", "slide", "<axis xyz='" + std::string(axis) + "'/>" + Limits)));
		const auto &j = s.GetJoints()[0];
		Near(j.mAxis.value(), {0, std::sqrt(0.5), -std::sqrt(0.5)});
		Check(j.mType == SceneJointType::Prismatic && j.mLimits->mLower == -1 && j.mLimits->mUpper == 2 && j.mLimits->mEffort == 4 && j.mLimits->mVelocity == 5, "Slider limits");
	}
}
const std::string Shapes = "<collision name='g'><geometry><box size='2 4 6'/></geometry></collision>"
						   "<collision><origin xyz='1 2 3'/><geometry><sphere radius='0.25'/></geometry></collision>"
						   "<visual name='g'><geometry><cylinder radius='2' length='6'/></geometry><origin xyz='6 5 4'/></visual>"
						   "<visual><geometry><sphere radius='1'/></geometry></visual>";
void			  Branch()
{
	const auto s = Good(Robot(Joint("weld", "fixed", "base", "a") + Joint("guide", "prismatic", "base", "b", Limits) + Joint("pivot", "revolute", "b", "c", Limits) +
							  Link("c") + Link("b") + "<link name='base'>" + Shapes + "</link>" + Link("a")));
	Check(s.GetRoot() == 2 && s.GetLinks().size() == 4 && s.GetJoints().size() == 3, "Branch topology");
	const auto joints = s.GetJoints();
	Check(joints[0].mParent == 2 && joints[0].mChild == 3 && !joints[0].mAxis && joints[1].mParent == 2 && joints[1].mChild == 1 && joints[2].mParent == 1 && joints[2].mChild == 0, "Branch endpoints");
	const auto &l = s.GetLinks()[2];
	Check(l.mCollisions.size() == 2 && l.mVisuals.size() == 2 && !l.mInertial && l.mVisuals[0].mName == "g" && !l.mCollisions[1].mName, "Ordered geometry");
	Check(std::get<Box>(l.mCollisions[0].mShape).GetHalfExtents() == std::array{1., 2., 3.} && std::get<Sphere>(l.mCollisions[1].mShape).GetRadius() == 0.25, "Box and sphere dimensions");
	const auto &c = std::get<Cylinder>(l.mVisuals[0].mShape);
	Check(c.GetRadius() == 2 && c.GetHalfHeight() == 3, "Cylinder dimensions");
	Near(l.mCollisions[1].mLinkFromShape.GetPosition(), {1, 2, 3});
	Near(l.mVisuals[0].mLinkFromShape.GetPosition(), {6, 5, 4});
}
// Fixed-axis roll, pitch, yaw evaluated independently on a column vector.
Vec3 Rotate(Vec3 v, double roll, double pitch, double yaw)
{
	const Vec3 x{v.mX, std::cos(roll) * v.mY - std::sin(roll) * v.mZ, std::sin(roll) * v.mY + std::cos(roll) * v.mZ};
	const Vec3 y{std::cos(pitch) * x.mX + std::sin(pitch) * x.mZ, x.mY, -std::sin(pitch) * x.mX + std::cos(pitch) * x.mZ};
	return {std::cos(yaw) * y.mX - std::sin(yaw) * y.mY, std::sin(yaw) * y.mX + std::cos(yaw) * y.mY, y.mZ};
}
void Rpy()
{
	double maxBasisError = 0;
	for (auto [pitch, text] : {std::pair{-0.47, "-0.47"}, std::pair{std::numbers::pi / 2 - 1e-13, "1.5707963267947966"}})
	{
		const auto	s = Good(Robot(Link("a") + "<link name='b'><visual><origin xyz='3 2 0' rpy='0 0 1.5707963267948966'/>"
											   "<geometry><sphere radius='1'/></geometry></visual></link>" +
								   Joint("j", "revolute", "a", "b", "<origin rpy='0.31 " + std::string(text) + " 0.83'/>" + Limits)));
		const auto &frame = s.GetJoints()[0].mParentFromJoint;
		for (Vec3 basis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}})
		{
			const auto error = (frame.TransformDirection(basis) - Rotate(basis, 0.31, pitch, 0.83)).Length();
			Check(error <= 1e-12, "RPY basis-vector error exceeds 1e-12");
			maxBasisError = std::max(maxBasisError, error);
		}
		const auto &g = s.GetLinks()[1].mVisuals[0].mLinkFromShape;
		Near(g.TransformPoint({1, 0, 0}), {3, 3, 0});
		Near(g.TransformDirection({1, 0, 0}), {0, 1, 0});
		Near((frame * g).TransformPoint({1, 0, 0}), Rotate({3, 3, 0}, 0.31, pitch, 0.83));
	}
	std::cout << "Maximum RPY basis-vector error " << maxBasisError << '\n';
}
SceneGeometry GeometryAfterFailedEmplace()
{
	SceneGeometry geometry;
	try
	{
		geometry.mShape.emplace<Sphere>(-1);
	}
	catch (const std::invalid_argument &)
	{
		return geometry;
	}
	throw std::runtime_error("Sphere accepted a negative radius");
}
void CheckGeometryResult(const SceneShape &shape, const SceneImportResult &result, std::string_view path)
{
	// A failed emplace may preserve the original alternative on some standard libraries.
	if (shape.valueless_by_exception())
	{
		Check(!result.mScene && result.mReport.HasErrors(), "Published a valueless scene shape");
		Check(Diagnostic(result, Code::InvalidGeometry).mLocation.mPath == path, "Missing geometry location");
	}
	else
		Check(std::holds_alternative<Plane>(shape) && result.mScene && !result.mReport.HasErrors(), "Rejected the preserved shape");
}
void Native()
{
	SceneDraft draft;
	draft.mName = "tree";
	draft.mLinks.emplace_back().mName = "base";
	auto &link = draft.mLinks.emplace_back();
	link.mName = "arm";
	auto &i = link.mInertial.emplace();
	i.mMass = 2;
	i.mIxx = 3;
	i.mIxy = 0.1;
	i.mIxz = -0.2;
	i.mIyy = 4;
	i.mIyz = 0.3;
	i.mIzz = 5;
	i.mLinkFromInertial = Transform({0, 0, -0.5}, Quat::FromAxisAngle({0, 0, 1}, 0.5));
	link.mCollisions.push_back({"box", {}, Box({1, 2, 3})});
	auto &j = draft.mJoints.emplace_back();
	j.mName = "pivot";
	j.mParent = "base";
	j.mChild = "arm";
	j.mType = SceneJointType::Revolute;
	j.mAxis = Vec3{0, 4, 0};
	j.mLimits = SceneJointLimits{-1, 2, 4, 5};
	auto	   result = ValidateScene(draft);
	const auto xml = Good(Robot(Link("base") + "<link name='arm'>" + Inertia + "<collision name='box'><geometry><box size='2 4 6'/></geometry></collision></link>" +
								Joint("pivot", "revolute", "base", "arm", "<axis xyz='0 1 0'/>" + Limits)));
	Check(result.mScene.has_value(), "Valid native tree refused");
	const auto &native = *result.mScene;
	Check(native.GetRoot() == xml.GetRoot() && native.GetLinks().size() == xml.GetLinks().size() && native.GetJoints().size() == xml.GetJoints().size(), "Native tree counts");
	const auto &a = native.GetLinks()[1], &b = xml.GetLinks()[1];
	const auto &ia = *a.mInertial, &ib = *b.mInertial;
	Check(a.mName == b.mName && ia.mMass == ib.mMass && ia.mIxx == ib.mIxx && ia.mIyy == ib.mIyy && ia.mIzz == ib.mIzz && ia.mIxy == ib.mIxy && ia.mIxz == ib.mIxz && ia.mIyz == ib.mIyz, "Native inertial equivalence");
	Near(ia.mLinkFromInertial.TransformPoint({1, 1, 1}), ib.mLinkFromInertial.TransformPoint({1, 1, 1}));
	Check(a.mCollisions[0].mName == b.mCollisions[0].mName && std::get<Box>(a.mCollisions[0].mShape).GetHalfExtents() == std::get<Box>(b.mCollisions[0].mShape).GetHalfExtents(), "Native geometry");
	const auto &ja = native.GetJoints()[0], &jb = xml.GetJoints()[0];
	Check(ja.mName == jb.mName && ja.mType == jb.mType && ja.mParent == jb.mParent && ja.mChild == jb.mChild && ja.mLimits->mLower == jb.mLimits->mLower && ja.mLimits->mUpper == jb.mLimits->mUpper && ja.mLimits->mEffort == jb.mLimits->mEffort && ja.mLimits->mVelocity == jb.mLimits->mVelocity, "Native joint equivalence");
	Near(*ja.mAxis, *jb.mAxis);
	link.mCollisions.front().mShape = Plane{};
	link.mVisuals.push_back({{}, {}, HalfSpace{}});
	auto planes = ValidateScene(draft);
	Check(planes.mScene && std::holds_alternative<Plane>(planes.mScene->GetLinks()[1].mCollisions[0].mShape) && std::holds_alternative<HalfSpace>(planes.mScene->GetLinks()[1].mVisuals[0].mShape), "Native plane and half space");
	SceneProvenance provenance;
	provenance.mSourceId = Source;
	link.mVisuals.push_back(GeometryAfterFailedEmplace());
	CheckGeometryResult(link.mVisuals.back().mShape, ValidateScene(draft, provenance), "/asset/link[2]/visual[2]");
	link.mVisuals.pop_back();
	j.mParent = "unknown";
	Check(!ValidateScene(draft).mScene, "Native unresolved reference");
	link.mName = "changed";
	i.mMass = -1;
	Check(a.mName == "arm" && ia.mMass == 2 && ja.mParent == 0 && std::holds_alternative<Box>(a.mCollisions[0].mShape), "Writable draft alias reached frozen scene");
}
void Topology()
{
	Bad(Robot(""), Code::DisconnectedTree);
	Bad(Robot(Link("a") + Link("b")), Code::DisconnectedTree);
	Bad(Robot(Link("a") + Joint("a", "fixed", "a", "a")), Code::SelfJoint);
	Bad(Robot(Link("a") + Link("b") + Joint("x", "fixed", "a", "b") + Joint("y", "fixed", "b", "a")), Code::Cycle);
	Bad(Robot(Link("root") + Link("a") + Link("b") + Joint("x", "fixed", "a", "b") + Joint("y", "fixed", "b", "a")), Code::Cycle);
	Bad(Robot(Link("a") + Link("b") + Link("c") + Joint("x", "fixed", "a", "b") + Joint("y", "fixed", "c", "b")), Code::MultipleParents);
	Bad(Robot(Link("a") + Link("b") + Link("c") + Joint("x", "fixed", "a", "b") + Joint("x", "fixed", "b", "c")), Code::DuplicateName);
	auto		duplicate = Import(Robot(Link("a") + Link("a")));
	const auto &d = Diagnostic(duplicate, Code::DuplicateName);
	Check(d.mFirstDefinition && d.mLocation.mPath == "/robot/link[2]/@name" && d.mFirstDefinition->mPath == "/robot/link[1]/@name", "First definition missing");
	const auto	xml = Robot(Link("a") + Link("b") + Joint("move", "prismatic", "a", "b") + "\r\n" + Joint("broken", "fixed", "b", "missing"));
	auto		failed = Import(xml);
	const auto &entry = Diagnostic(failed, Code::UnknownLink);
	Check(!failed.mScene && entry.mLocation.mPath == "/robot/joint[2]/child/@link" && entry.mLocation.mOffset == xml.find("missing") && entry.mLocation.mLine == 2 && entry.mLocation.mColumn == xml.find("missing") - xml.find('\n') && entry.mMessage.find("broken") != std::string::npos, "Forward reference diagnostic");
	Diagnostic(failed, Code::MissingJointLimit, ImportSeverity::Warning);
	for (auto wrap : {"visual", "collision"})
	{
		const auto g = "<" + std::string(wrap) + " name='g'><geometry><sphere radius='1'/></geometry></" + wrap + ">";
		Bad(Robot("<link name='a'>" + g + g + "</link>"), Code::DuplicateName);
	}
}
void Fields()
{
	auto withJoint = [](const std::string &type, const std::string &extra)
	{ return Robot(Link("a") + Link("b") + Joint("j", type, "a", "b", extra)); };
	for (auto number : {"NaN", "-Inf", "1e309", "1e-999", "0x1p0", "1foo", "+-2", "++1", "1 2"})
		Bad(withJoint("revolute", "<limit lower='" + std::string(number) + "' upper='1'/>"), Code::InvalidNumber);
	for (auto vector : {"1 2", "0 0 1 0", "0,0,1", "1 1 1.0f"})
		Bad(withJoint("prismatic", "<axis xyz='" + std::string(vector) + "'/>"), Code::InvalidNumber);
	Bad(withJoint("prismatic", "<axis xyz='0 0 0'/>"), Code::InvalidAxis);
	Bad(withJoint("fixed", "<axis xyz='1 0 0'/>"), Code::InvalidAxis);
	Bad(withJoint("fixed", Limits), Code::InvalidLimits);
	Bad(withJoint("revolute", "<limit lower='2' upper='1'/>"), Code::InvalidLimits);
	Bad(withJoint("revolute", "<limit lower='0' upper='1' effort='-1'/>"), Code::InvalidLimits);
	Bad(withJoint("revolute", "<limit upper='1'/>"), Code::MissingField);
	Bad(withJoint("revolute", "<axis/>"), Code::MissingField);
	Bad(withJoint("revolute", "<origin/><origin/>"), Code::DuplicateField);
	Bad(withJoint("revolute", "<mimic joint='j'/>"), Code::UnsupportedElement);
	for (auto type : {"continuous", "floating", "planar"})
		Bad(withJoint(type, ""), Code::UnsupportedJointType);
	auto inertia = [](std::string mass, std::string tensor)
	{ return Robot("<link name='a'><inertial><mass value='" + mass + "'/><inertia " + tensor + "/></inertial></link>"); };
	const std::string zero = "ixx='0' iyy='0' izz='0' ixy='0' ixz='0' iyz='0'";
	Good(inertia("1", zero));
	Bad(inertia("0", zero), Code::InvalidInertia);
	Bad(inertia("1", "ixx='1' iyy='1' izz='3' ixy='0' ixz='0' iyz='0'"), Code::InvalidInertia);
	Bad(inertia("1", "ixx='1' iyy='1' izz='1' ixy='0.4' ixz='0.4' iyz='0.4'"), Code::InvalidInertia);
	Bad(inertia("1", "ixx='1'"), Code::MissingField);
	for (auto kind : {"visual", "collision"})
	{
		auto geometry = [&](std::string s)
		{ return Robot("<link name='a'><" + std::string(kind) + "><geometry>" + s + "</geometry></" + kind + "></link>"); };
		for (auto shape : {"<mesh/>", "<plane/>", "<halfspace/>"})
			Bad(geometry(shape), Code::UnsupportedElement);
		Bad(geometry("<box size='1 0 1'/>"), Code::InvalidGeometry);
		Bad(geometry("<sphere radius='-1'/>"), Code::InvalidGeometry);
		Bad(geometry("<cylinder radius='1' length='5e-324'/>"), Code::InvalidGeometry);
		Bad(geometry("<sphere radius='1'/><box size='1 1 1'/>"), Code::DuplicateField);
		Bad(geometry(""), Code::MissingField);
	}
	Bad("<robot name='a' version='1.1'/>", Code::UnsupportedVersion);
	Bad(Robot("<origin/>"), Code::UnsupportedElement);
	Bad(Robot("<link name='x' density='1'/>"), Code::UnsupportedAttribute);
	Bad(Robot(Link(" a")), Code::InvalidName);
	auto r = Import(withJoint("revolute", ""));
	Check(r.mScene && !r.mScene->GetJoints()[0].mLimits, "Missing limit inference");
	Diagnostic(r, Code::MissingJointLimit, ImportSeverity::Warning);
}
void Xml()
{
	const std::string treeCharacter = "\xE6\x9C\xA8";
	auto			  checkDisplayName = [](const std::string &name, const std::string &expected)
	{
		auto result = Import(Robot("<link name='" + name + "' unsupported='1'/>"));
		Check(Diagnostic(result, Code::UnsupportedAttribute).mLocation.mName == expected, "Incorrect UTF-8 diagnostic display name");
	};
	const std::string prefix(79, 'a');
	checkDisplayName(prefix + treeCharacter, prefix + "...");
	const std::string exact = std::string(77, 'a') + treeCharacter;
	checkDisplayName(exact, exact);
	checkDisplayName(exact + "z", exact + "...");
	auto legal = Good("\xEF\xBB\xBF<?xml version='1.0' encoding=\"utf-8\"?>\r\n<!--ok--><robot name='&quot;&lt;&gt;&apos;&amp;'><link name='\xE6\x9C\xA8'/></robot>");
	Check(legal.GetProvenance().mAssetName == "\"<>'&" && legal.GetLinks()[0].mName == "\xE6\x9C\xA8", "XML entity and UTF-8 decoding");
	for (auto xml : {"", "<", "<robot", "<robot name='x", "<robot name=x/>", "<robot name='<'/>", "<robot></link>", "<robot/><!--a--b-->",
					 "<robot name='a'><material><x></material></robot>", "<robot/>x", "<robot/><root/>", "<!--", "<robot name='x'  >"})
		Bad(xml, Code::MalformedXml);
	for (auto xml : {"<?xml version='1.1'?><robot/>", "<?xml version='1.0' encoding='ASCII'?><robot/>", "<?pi x?>", "<!DOCTYPE robot>",
					 "<robot><![CDATA[text]]></robot>", "<r:robot/>", "<robot xmlns='urn:test'/>", "<robot name='&custom;'/>", "<robot name='&#49;'/>", "<robot name='&'/>"})
		Bad(xml, Code::UnsupportedXmlFeature);
	Bad("<robot name='a' name='b'/>", Code::DuplicateField);
	const std::string broken = "<robot name='r'>\r\n<link name='two &bad;'/></robot>";
	auto			  failed = Import(broken);
	const auto		 &at = Diagnostic(failed, Code::UnsupportedXmlFeature).mLocation;
	Check(at.mOffset == broken.find('&') && at.mLine == 2 && at.mColumn == 17 && at.mPath == "/robot/link[1]/@name", "Entity error location");
	Check(failed.mReport.mProvenance.mAssetName == "r", "Lost robot name after lexical failure");
	auto normalized = Good(Robot(Link("first\r\nsecond")));
	Check(normalized.GetLinks()[0].mName == "first second", "XML attribute whitespace normalization");
	for (std::string invalid : {"\x01", "\xC0\x80", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xEF\xBF\xBE"})
		Bad(Robot(Link(invalid)), Code::MalformedXml);
	Bad(Robot(Link(std::string(1, '\0'))), Code::MalformedXml);
	auto material = "<material name='paint'><color rgba='1 1 1 1'/><extension>ok &amp; ok</extension></material>"s;
	auto xml = Robot("<link name='a'><visual>" + material + "<geometry><sphere radius='+1e0'/></geometry></visual></link>");
	auto r = Import(xml);
	Check(r.mScene && r.mScene->GetLinks()[0].mVisuals.size() == 1 && r.mReport.mDiagnostics.size() == 1, "Skipped material lost geometry");
	auto &l = Diagnostic(r, Code::SkippedAppearance, ImportSeverity::Warning).mLocation;
	Check(l.mPath == "/robot/link[1]/visual[1]/material" && l.mOffset == xml.find(material) && l.mEndOffset == xml.find(material) + material.size(), "Skipped range");
	auto again = Import(xml);
	Check(again.mReport.mDiagnostics.size() == 1 && again.mReport.mDiagnostics[0].mLocation.mOffset == l.mOffset, "Nondeterministic import");
}
void Resources()
{
	const auto		  minimal = Robot(Link("l"));
	const std::string maxBytes = minimal + std::string(8 * 1024 * 1024 - minimal.size(), ' ');
	Good(maxBytes);
	Bad(maxBytes + " ", Code::ResourceLimit);
	auto nested = [](int depth)
	{
		std::string body;
		for (int i = 0; i < depth; ++i)
			body += "<x>";
		for (int i = 0; i < depth; ++i)
			body += "</x>";
		return Robot(Link("a") + "<material>" + body + "</material>");
	};
	Good(nested(126));
	Bad(nested(127), Code::ResourceLimit);
	std::string attrs;
	for (int i = 0; i < 32; ++i)
		attrs += " a" + std::to_string(i) + "='x'";
	Good(Robot(Link("a") + "<material" + attrs + "/>"));
	Bad(Robot(Link("a") + "<material" + attrs + " more='x'/>"), Code::ResourceLimit);
	std::string nodes;
	for (std::size_t i = 0; i < 99997; ++i)
		nodes += "<x/>";
	Good(Robot(Link("a") + "<material>" + nodes + "</material>"));
	Bad(Robot(Link("a") + "<material>" + nodes + "<x/></material>"), Code::ResourceLimit);
	std::string unknown;
	for (int i = 0; i < 129; ++i)
		unknown += "<bad/>";
	auto errors = Import(Robot(unknown));
	Check(!errors.mScene && errors.mReport.mDiagnostics.size() == 128 && errors.mReport.mDiagnostics.back().mCode == Code::DiagnosticLimitReached, "Diagnostic budget");
}
class TestAdapter final : public SceneFormatAdapter
{
  public:
	SceneDraft			mDraft;
	mutable std::string mSeen;
	SceneAdapterInfo	GetInfo() const override { return {"test.2", "s1", "fixture", "defaults"}; }
	SceneDecodeResult	Decode(const SceneImportSource &source) const override
	{
		mSeen = source.mText;
		return {mDraft, {}, {}};
	}
};
void ReplaceAdapter()
{
	SceneImportResult held;
	{
		TestAdapter adapter;
		adapter.mDraft.mName = "sentinel";
		auto &link = adapter.mDraft.mLinks.emplace_back();
		link.mName = "private";
		auto config = DefaultSceneImportCapabilities();
		config.Replace(SceneFormatAdapterSlot("urdf").Borrow("test.external", adapter));
		auto text = Robot(Link("default"));
		held = ImportScene({"urdf", Source, text}, config);
		Check(adapter.mSeen == text && held.mScene && held.mScene->GetLinks()[0].mName == "private", "Replacement did not receive input");
		const auto &p = held.mScene->GetProvenance();
		Check(p.mReplaced && p.mSlot == "hibiki.scene.format.urdf" && p.mAssetName == "sentinel" && p.mAdapterId == "test.external" && p.mAdapterVersion == "test.2" && p.mSubsetVersion == "s1" && p.mSourceId == Source && p.mFormat == "urdf", "Selected provider provenance");
		auto official = Import(text);
		Check(official.mScene && !official.mReport.mProvenance.mReplaced && official.mReport.mProvenance.mAdapterId == "hibiki.urdf.subset" && official.mScene->GetLinks()[0].mName == "default", "Default provider isolation");
		auto &collision = link.mCollisions.emplace_back(GeometryAfterFailedEmplace());
		collision.mName = "base-shape";
		link.mCollisionLocations.emplace_back().mPath = "/external/collisions/base-shape";
		CheckGeometryResult(collision.mShape, ImportScene({"urdf", Source, text}, config), "/external/collisions/base-shape");
		adapter.mDraft.mLinks.clear();
		auto invalid = ImportScene({"urdf", Source, text}, config);
		Check(!invalid.mScene && invalid.mReport.mProvenance.mReplaced, "Replacement bypassed validation");
		Diagnostic(invalid, Code::DisconnectedTree);
	}
	Check(held.mReport.mProvenance.mSourceId == Source && held.mScene->GetLinks()[0].mName == "private", "Result outlived input, provider and configuration");
	CapabilityConfig wrong;
	int				 n = 1;
	wrong.Add(CapabilitySlot<const int>("hibiki.scene.format.urdf").Borrow("other", n));
	auto result = ImportScene({"urdf", Source, ""}, wrong);
	Check(!result.mScene && result.mReport.mProvenance.mSlot == "hibiki.scene.format.urdf", "Wrong binding accepted");
	Diagnostic(result, Code::UnavailableAdapter);
	auto missing = ImportScene({"URDF", Source, ""});
	Check(!missing.mScene && missing.mReport.mProvenance.mFormat == "URDF", "Missing format provenance");
	Diagnostic(missing, Code::UnavailableAdapter);
	CapabilityConfig failed;
	failed.Add(SceneFormatAdapterSlot("urdf").Factory("null", []
													  { return std::unique_ptr<TestAdapter>{}; }));
	Diagnostic(ImportScene({"urdf", Source, ""}, failed), Code::UnavailableAdapter);
}
} // namespace
int main(int argc, char **argv)
{
	using Test = std::pair<std::string_view, void (*)()>;
	const std::array cases{Test{"pendulum", Pendulum}, Test{"slider", Slider}, Test{"branch", Branch}, Test{"native", Native}, Test{"rpy", Rpy},
						   Test{"topology", Topology}, Test{"fields", Fields}, Test{"xml", Xml}, Test{"resources", Resources}, Test{"plugin", ReplaceAdapter}};
	try
	{
		for (auto [name, test] : cases)
			if (argc == 2 && name == argv[1])
			{
				test();
				return 0;
			}
	}
	catch (const std::exception &e)
	{
		std::cerr << e.what() << '\n';
	}
	return 1;
}
