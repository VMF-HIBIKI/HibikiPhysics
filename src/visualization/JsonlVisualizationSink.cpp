#include <HibikiPhysics/VisualizationSinks.h>
#include <array>
#include <charconv>
#include <limits>
#include <ostream>
#include <string_view>
#include <utility>

namespace HibikiPhysics
{
namespace
{
// Build a whole record without consulting or changing the destination's locale or flags.
class Record
{
  public:
	std::string mBytes;

	void String(std::string_view inText)
	{
		constexpr std::string_view hex = "0123456789abcdef";
		mBytes += '"';
		for (const char ch : inText)
		{
			switch (ch)
			{
			case '"':
				mBytes += "\\\"";
				break;
			case '\\':
				mBytes += "\\\\";
				break;
			case '\n':
				mBytes += "\\n";
				break;
			case '\r':
				mBytes += "\\r";
				break;
			case '\t':
				mBytes += "\\t";
				break;
			default:
				const auto byte = static_cast<unsigned char>(ch);
				if (byte < 0x20)
				{
					mBytes += "\\u00";
					mBytes += hex[byte >> 4];
					mBytes += hex[byte & 15];
				}
				else
					mBytes += ch;
			}
		}
		mBytes += '"';
	}

	void Integer(std::uintmax_t inValue)
	{
		std::array<char, 32> digits;
		const auto [end, ec] = std::to_chars(digits.data(), digits.data() + digits.size(), inValue);
		if (ec != std::errc{})
			throw std::length_error("integer encoding failed");
		mBytes.append(digits.data(), end);
	}

	void Number(double inValue)
	{
		if (inValue == 0)
		{
			mBytes += '0';
			return;
		}
		std::array<char, 64> digits;
		const auto [end, ec] = std::to_chars(digits.data(), digits.data() + digits.size(), inValue, std::chars_format::general, std::numeric_limits<double>::max_digits10);
		if (ec != std::errc{})
			throw std::length_error("double encoding failed");
		const std::string_view text(digits.data(), static_cast<std::size_t>(end - digits.data()));
		const auto			   e = text.find_first_of("eE");
		mBytes += text.substr(0, e);
		if (e != text.npos)
		{
			auto exponent = text.substr(e + 1);
			mBytes += 'e';
			if (exponent.front() == '-')
				mBytes += '-';
			if (exponent.front() == '-' || exponent.front() == '+')
				exponent.remove_prefix(1);
			while (exponent.size() > 1 && exponent.front() == '0')
				exponent.remove_prefix(1);
			mBytes += exponent;
		}
	}

	template <class Range, class Write>
	void Array(const Range &inValues, Write inWrite)
	{
		mBytes += '[';
		bool first = true;
		for (const auto &value : inValues)
		{
			if (!first)
				mBytes += ',';
			first = false;
			inWrite(value);
		}
		mBytes += ']';
	}

	void Vector(Vec3 v) { Numbers(std::array{v.mX, v.mY, v.mZ}); }
	template <std::size_t N>
	void Numbers(const std::array<double, N> &values)
	{
		Array(values, [this](double v)
			  { Number(v); });
	}
	void Pose(const Transform &t)
	{
		mBytes += R"({"p":)";
		Vector(t.GetPosition());
		mBytes += R"(,"q":)";
		Numbers(t.GetRotation().ToXYZW());
		mBytes += '}';
	}

	void Shape(const Sphere &s)
	{
		mBytes += R"({"kind":"sphere","radius":)";
		Number(s.GetRadius());
		mBytes += '}';
	}
	void Shape(const Box &s)
	{
		mBytes += R"({"kind":"box","half_extents":)";
		Numbers(s.GetHalfExtents());
		mBytes += '}';
	}
	void Shape(Plane) { mBytes += R"({"kind":"plane"})"; }
	void Shape(HalfSpace) { mBytes += R"({"kind":"half_space"})"; }
	void Shape(const Capsule &s)
	{
		mBytes += R"({"kind":"capsule","radius":)";
		Number(s.GetRadius());
		mBytes += R"(,"half_cylinder_length":)";
		Number(s.GetHalfCylinderLength());
		mBytes += '}';
	}
	void Shape(const Cylinder &s)
	{
		mBytes += R"({"kind":"cylinder","radius":)";
		Number(s.GetRadius());
		mBytes += R"(,"half_height":)";
		Number(s.GetHalfHeight());
		mBytes += '}';
	}
	void Shape(const TriangleMesh &s)
	{
		mBytes += R"({"kind":"triangle_mesh","vertices":)";
		Array(s.GetVertices(), [this](Vec3 v)
			  { Vector(v); });
		mBytes += R"(,"faces":)";
		Array(s.GetFaces(), [this](const auto &face)
			  { Array(face, [this](auto i)
					  { Integer(i); }); });
		mBytes += '}';
	}

	void Geometry(const VisualizationGeometry &g)
	{
		mBytes += R"({"id":)";
		String(g.mId);
		mBytes += R"(,"entity":)";
		String(g.mEntity);
		mBytes += R"(,"local":)";
		Pose(g.mEntityFromGeometry);
		mBytes += R"(,"shape":)";
		std::visit([this](const auto &s)
				   { Shape(s); }, g.mShape);
		mBytes += '}';
	}

	void Contact(const VisualizationContact &c)
	{
		mBytes += R"({"entity_a":)";
		String(c.mEntityA);
		mBytes += R"(,"entity_b":)";
		String(c.mEntityB);
		mBytes += R"(,"point":)";
		Vector(c.mPoint);
		mBytes += R"(,"normal":)";
		Vector(c.mNormal);
		mBytes += R"(,"gap":)";
		Number(c.mGap);
		mBytes += R"(,"tangent_force":)";
		if (c.mTangentForce)
			Vector(*c.mTangentForce);
		else
			mBytes += "null";
		mBytes += R"(,"state":)";
		if (c.mState)
			String(*c.mState);
		else
			mBytes += "null";
		mBytes += '}';
	}

	void Event(const VisualizationEvent &e)
	{
		mBytes += R"({"source":)";
		String(e.mDiagnostic.mSource);
		mBytes += R"(,"code":)";
		String(e.mDiagnostic.mCode);
		mBytes += R"(,"message":)";
		String(e.mDiagnostic.mMessage);
		mBytes += R"(,"metrics":)";
		Array(e.mMetrics, [this](const VisualizationMetric &metric)
			  {
            mBytes += R"({"name":)";
            String(metric.mName);
            mBytes += R"(,"unit":)";
            String(metric.mUnit);
            mBytes += R"(,"value":)";
            Number(metric.mValue);
            mBytes += '}'; });
		mBytes += '}';
	}
};

std::ostream &Output(std::ostream *inStream)
{
	if (!inStream)
		throw std::invalid_argument("null visualization output");
	if (!inStream->good())
		throw std::ios_base::failure("visualization output is not open for writing");
	return *inStream;
}
} // namespace

JsonlVisualizationSink::JsonlVisualizationSink(std::ostream &ioOutput, VisualizationWorldFilter inFilter)
	: VisualizationSink(std::move(inFilter)), mOutput(Output(&ioOutput))
{
}
JsonlVisualizationSink::JsonlVisualizationSink(std::unique_ptr<std::ostream> inOutput, VisualizationWorldFilter inFilter)
	: VisualizationSink(std::move(inFilter)), mOwned(std::move(inOutput)), mOutput(Output(mOwned.get()))
{
}
JsonlVisualizationSink::~JsonlVisualizationSink() = default;

void JsonlVisualizationSink::WriteLine(std::string inLine)
{
	inLine += '\n';
	if (!std::in_range<std::streamsize>(inLine.size()))
		throw std::length_error("visualization record too large");
	bool failed = false;
	try
	{
		mOutput.write(inLine.data(), static_cast<std::streamsize>(inLine.size()));
		mOutput.flush();
	}
	catch (...)
	{
		failed = true;
	}
	if (failed || !mOutput.good())
		FailOutput();
}

void JsonlVisualizationSink::OnScene(const VisualizationScene &inScene)
{
	Record line;
	line.mBytes = R"({"version":1,"type":"scene","world_count":")";
	line.Integer(inScene.mWorldCount);
	line.mBytes += R"(","entities":)";
	line.Array(inScene.mEntities, [&](const auto &entity)
			   { line.String(entity); });
	line.mBytes += R"(,"geometry":)";
	line.Array(inScene.mGeometry, [&](const auto &g)
			   { line.Geometry(g); });
	line.mBytes += '}';
	WriteLine(std::move(line.mBytes));
}

void JsonlVisualizationSink::OnFrame(const VisualizationFrame &inFrame)
{
	Record line;
	line.mBytes = R"({"version":1,"type":"frame","world":")";
	line.Integer(inFrame.mWorld);
	line.mBytes += R"(","time":)";
	line.Number(inFrame.mTime);
	line.mBytes += R"(,"accepted_steps":")";
	line.Integer(inFrame.mAcceptedSteps);
	line.mBytes += R"(","poses":)";
	line.Array(inFrame.mPoses, [&](const auto &p)
			   {
        line.mBytes += R"({"entity":)";
        line.String(p.mEntity);
        line.mBytes += R"(,"pose":)";
        line.Pose(p.mWorldFromEntity);
        line.mBytes += '}'; });
	line.mBytes += R"(,"contacts":)";
	if (inFrame.mContacts)
		line.Array(*inFrame.mContacts, [&](const auto &c)
				   { line.Contact(c); });
	else
		line.mBytes += "null";
	line.mBytes += R"(,"events":)";
	line.Array(inFrame.mEvents, [&](const auto &e)
			   { line.Event(e); });
	line.mBytes += '}';
	WriteLine(std::move(line.mBytes));
}

CapabilityRegistration JsonlVisualizationPlugin(std::function<std::unique_ptr<std::ostream>()> inOpenOutput, VisualizationWorldFilter inFilter)
{
	if (!inOpenOutput)
		throw std::invalid_argument("openOutput callable required");
	return VisualizationSinkSlot().Factory("hibiki.visualization.jsonl", [open = std::move(inOpenOutput), filter = std::move(inFilter)]
										   { return std::make_unique<JsonlVisualizationSink>(open(), filter); });
}
} // namespace HibikiPhysics
