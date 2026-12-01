#include <HibikiPhysics/Scene.h>
#include <HibikiPhysics/VisualizationSinks.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <numbers>
#include <sstream>

namespace
{
using namespace HibikiPhysics;
using Filter = VisualizationWorldFilter;
using Limits = std::numeric_limits<double>;

void Check(bool condition, const char *expectation)
{
	if (!condition)
		throw std::runtime_error(expectation);
}

template <class Error, class Action>
void Reject(Action action)
{
	try
	{
		action();
	}
	catch (const Error &)
	{
		return;
	}
	throw std::runtime_error("expected exception");
}

VisualizationScene Scene()
{
	return {3, {"body", "ground"}, {{"ball", "body", Transform{{1, 0, 0}, {}}, Sphere(0.5)}, {"box", "body", {}, Box({1, 2, 3})}, {"plane", "ground", {}, Plane{}}, {"region", "ground", {}, HalfSpace{}}, {"capsule", "body", {}, Capsule(0.25, 0)}, {"cylinder", "body", {}, Cylinder(0.75, 2)}, {"mesh", "ground", {}, TriangleMesh({{0, 0, 0}, {2, 1, 0}, {0, 3, 4}}, {{2, 0, 1}})}}};
}
VisualizationFrame Frame(WorldIndex world = 0)
{
	const double	   t = static_cast<double>(world);
	VisualizationFrame frame{world, t, std::numeric_limits<std::uint64_t>::max(), {{"ground", {}}, {"body", Transform{{10 + t, 0, -0.0}, Quat::FromAxisAngle({0, 0, 1}, std::numbers::pi / 2)}}}, std::vector<VisualizationContact>{{"body", "ground", {1, 2, 3}, {0, 0, 1}, -0.25, Vec3{Limits::max(), 0, 0}, {}}, {"ground", "body", {}, {1, 0, 0}, -0.0, {}, "sticking"}}, {}};
	using namespace std::string_literals;
	frame.mEvents.push_back({{world, t, frame.mAcceptedSteps, "solver", "contact", "\"\\\n\r\t\b\f\0:\xe9\x9b\xaa"s},
							 {{"tiny", "m", Limits::denorm_min()}, {"large", "N", Limits::max()}, {"next", "1", std::nextafter(1.0, 2.0)}, {"zero", "1", -0.0}}});
	return frame;
}

void Geometry()
{
	MemoryVisualizationSink sink(1, Filter::All());
	auto					scene = Scene();
	sink.SetScene(scene);
	scene.mEntities.clear();
	scene.mGeometry.clear();
	const auto &saved = sink.GetScene();
	Check(saved.mGeometry.size() == 7 && saved.mEntities.at(0) == "body", "owned scene snapshot");
	const auto &mesh = std::get<TriangleMesh>(saved.mGeometry.back().mShape);
	Check(mesh.GetFaces().at(0) == TriangleMesh::Face{2, 0, 1} && mesh.GetVertices().at(2).mZ == 4, "mesh winding and local vertices");
}
void Pose()
{
	MemoryVisualizationSink sink(1, Filter::All());
	sink.SetScene(Scene());
	sink.Submit(Frame());
	const auto pose = sink.GetFrames().front().mPoses.at(1).mWorldFromEntity * sink.GetScene().mGeometry.front().mEntityFromGeometry;
	Check((pose.GetPosition() - Vec3{10, 1, 0}).Length() < 1e-12, "world geometry position");
}

void SceneShapeValidation()
{
	auto  scene = Scene();
	auto &shape = scene.mGeometry.front().mShape;
	Reject<std::invalid_argument>([&]
								  { shape.emplace<Sphere>(-1.0); });
	// A library may preserve the previous alternative when emplace throws.
	if (!shape.valueless_by_exception())
		return;
	MemoryVisualizationSink memory(1, Filter::All());
	std::ostringstream		bytes;
	JsonlVisualizationSink	json(bytes, Filter::All());
	for (auto *sink : std::array<VisualizationSink *, 2>{&memory, &json})
	{
		try
		{
			sink->SetScene(scene);
			throw std::runtime_error("registered a valueless geometry");
		}
		catch (const std::invalid_argument &error)
		{
			Check(std::string_view(error.what()).find(scene.mGeometry.front().mId) != std::string_view::npos, "expected geometry ID in shape error");
		}
		Reject<std::logic_error>([&]
								 { (void)sink->GetScene(); });
	}
	Check(bytes.str().empty(), "invalid geometry wrote scene bytes");
	shape.emplace<Sphere>(0.5);
	memory.SetScene(scene);
	json.SetScene(scene);
	Check(memory.Submit(Frame()) && json.Submit(Frame()), "corrected geometry registration");
}

void MeshSnapshot()
{
	std::vector<Vec3>				vertices{{0, 0, 0}, {2, 1, 0}, {0, 3, 4}};
	std::vector<TriangleMesh::Face> faces{{2, 0, 1}};
	auto						   &vertex = vertices.back();
	auto						   &face = faces.front();
	VisualizationScene				scene{1, {"body"}, {{"mesh", "body", {}, TriangleMesh(std::move(vertices), std::move(faces))}}};
	vertex.mZ = Limits::quiet_NaN();
	face[0] = 99;
	MemoryVisualizationSink memory(1, Filter::All());
	std::ostringstream		bytes;
	JsonlVisualizationSink	json(bytes, Filter::All());
	memory.SetScene(scene);
	json.SetScene(scene);
	vertex.mZ = 5;
	face[0] = 0;
	for (const auto *sink : std::array<const VisualizationSink *, 2>{&memory, &json})
	{
		const auto &mesh = std::get<TriangleMesh>(sink->GetScene().mGeometry.front().mShape);
		Check(mesh.GetVertices().back().mZ == 4 && mesh.GetFaces().front() == TriangleMesh::Face{2, 0, 1}, "mesh snapshot retained caller buffers");
	}
	Check(bytes.str().find(R"("vertices":[[0,0,0],[2,1,0],[0,3,4]],"faces":[[2,0,1]])") != std::string::npos, "invalid mesh in JSONL scene");
}

void Filters()
{
	for (const auto &worlds : std::vector<std::vector<WorldIndex>>{{}, {2, 0}, {1}})
	{
		const auto				filter = worlds.empty() ? Filter::All() : Filter::Only(worlds);
		std::ostringstream		output;
		JsonlVisualizationSink	json(output, filter);
		MemoryVisualizationSink memory(4, filter);
		json.SetScene(Scene());
		memory.SetScene(Scene());
		std::size_t count = 0;
		for (auto world : std::array<WorldIndex, 4>{2, 0, 1, 2})
		{
			const bool selected = worlds.empty() || std::find(worlds.begin(), worlds.end(), world) != worlds.end();
			auto	   f = Frame(world);
			const auto before = output.str();
			Check(json.Submit(f) == selected && memory.Submit(f) == selected, "world selection");
			if (selected)
			{
				Check(memory.GetFrames().at(count++).mTime == f.mTime, "selected submission order");
				Check(output.str().size() > before.size(), "selected line");
			}
			else
				Check(output.str() == before, "filtered output");
		}
		Check(memory.GetFrames().size() == count && memory.GetDroppedFrameCount() == 0, "filtered frames do not evict");
	}
}
void Retention()
{
	for (std::size_t capacity : {1, 2})
	{
		MemoryVisualizationSink sink(capacity, Filter::All());
		sink.SetScene(Scene());
		for (auto world : std::array<WorldIndex, 4>{2, 0, 1, 2})
		{
			auto f = Frame(world);
			sink.Submit(f);
			f.mEvents.front().mDiagnostic.mSource.clear();
			f.mPoses.clear();
		}
		const auto &frames = sink.GetFrames();
		Check(frames.size() == capacity && sink.GetMaxFrames() == capacity && sink.GetDroppedFrameCount() == 4 - capacity, "bounded FIFO count");
		Check(frames.front().mWorld == (capacity == 1 ? 2U : 1U) && frames.back().mWorld == 2, "bounded FIFO order");
		Check(frames.back().mEvents.front().mDiagnostic.mSource == "solver" && frames.back().mPoses.size() == 2, "owned snapshot");
		sink.Clear();
		Check(frames.empty() && sink.GetDroppedFrameCount() == 0 && sink.Submit(Frame()), "clear and reuse scene");
	}
}

void Validation()
{
	Reject<std::invalid_argument>([]
								  { (void)Filter::Only({}); });
	Reject<std::invalid_argument>([]
								  { (void)Filter::Only({1, 1}); });
	Reject<std::invalid_argument>([]
								  { MemoryVisualizationSink sink(0, Filter::All()); });
	Reject<std::invalid_argument>([]
								  { MemoryVisualizationSink sink(1, Filter::Only({static_cast<WorldIndex>(-1)})); sink.SetScene(Scene()); });
	Reject<std::invalid_argument>([]
								  { (void)Transform{{Limits::infinity(), 0, 0}, {}}; });
	Reject<std::invalid_argument>([]
								  { (void)Quat::FromXYZW({0, 0, Limits::quiet_NaN(), 1}); });
	std::ostringstream				   out;
	JsonlVisualizationSink			   json(out, Filter::Only({0}));
	MemoryVisualizationSink			   memory(1, Filter::Only({0}));
	std::array<VisualizationSink *, 2> sinks{&json, &memory};
	for (auto *sink : sinks)
	{
		Reject<std::logic_error>([&]
								 { (void)sink->GetScene(); });
		Reject<std::logic_error>([&]
								 { sink->Submit(Frame()); });
		using MutateScene = void (*)(VisualizationScene &);
		const MutateScene invalidScenes[] = {
			[](auto &s)
			{ s.mWorldCount = 0; },
			[](auto &s)
			{ s.mEntities.front().clear(); },
			[](auto &s)
			{ s.mEntities.back() = s.mEntities.front(); },
			[](auto &s)
			{ s.mGeometry.front().mId.clear(); },
			[](auto &s)
			{ s.mGeometry.back().mId = s.mGeometry.front().mId; },
			[](auto &s)
			{ s.mGeometry.front().mEntity = "missing"; },
			[](auto &s)
			{ s.mEntities.front() = "\xc0\xaf"; },
		};
		for (auto breakScene : invalidScenes)
		{
			auto scene = Scene();
			breakScene(scene);
			const auto before = out.str();
			Reject<std::invalid_argument>([&]
										  { sink->SetScene(scene); });
			Reject<std::logic_error>([&]
									 { (void)sink->GetScene(); });
			Check(out.str() == before && memory.GetFrames().empty(), "scene validation side effects");
		}
		sink->SetScene(Scene());
		Reject<std::logic_error>([&]
								 { sink->SetScene(Scene()); });
	}

	auto rejected = [&](const VisualizationFrame &bad)
	{
		const auto	bytes = out.str();
		const auto	dropped = memory.GetDroppedFrameCount();
		const auto &previous = memory.GetFrames().front();
		for (auto *sink : sinks)
			Reject<std::invalid_argument>([&]
										  { sink->Submit(bad); });
		Check(out.str() == bytes && memory.GetDroppedFrameCount() == dropped && &memory.GetFrames().front() == &previous, "invalid frame changed capture");
		for (auto *sink : sinks)
			Check(sink->Submit(Frame()), "recover after validation error");
	};
	memory.Submit(Frame());
	using MutateFrame = void (*)(VisualizationFrame &);
	const MutateFrame invalidFrames[] = {
		[](auto &f)
		{ f.mWorld = static_cast<WorldIndex>(-1); },
		[](auto &f)
		{ f.mTime = -1; },
		[](auto &f)
		{ f.mTime = Limits::quiet_NaN(); },
		[](auto &f)
		{ f.mTime = Limits::infinity(); },
		[](auto &f)
		{ f.mTime = -Limits::infinity(); },
		[](auto &f)
		{ f.mPoses.pop_back(); },
		[](auto &f)
		{ f.mPoses.back() = f.mPoses.front(); },
		[](auto &f)
		{ f.mPoses.front().mEntity = "missing"; },
		[](auto &f)
		{ f.mContacts->front().mEntityA = "unknown"; },
		[](auto &f)
		{ f.mContacts->front().mEntityB = "body"; },
		[](auto &f)
		{ f.mContacts->front().mPoint.mX = Limits::infinity(); },
		[](auto &f)
		{ f.mContacts->front().mNormal = {}; },
		[](auto &f)
		{ f.mContacts->front().mNormal.mZ = 2; },
		[](auto &f)
		{ f.mContacts->front().mNormal.mX = Limits::quiet_NaN(); },
		[](auto &f)
		{ f.mContacts->front().mGap = Limits::quiet_NaN(); },
		[](auto &f)
		{ f.mContacts->front().mTangentForce->mZ = Limits::max(); },
		[](auto &f)
		{ f.mContacts->front().mTangentForce->mX = Limits::infinity(); },
		[](auto &f)
		{ f.mContacts->front().mState = ""; },
		[](auto &f)
		{ ++f.mEvents.front().mDiagnostic.mWorld; },
		[](auto &f)
		{ ++f.mEvents.front().mDiagnostic.mBoundaryTime; },
		[](auto &f)
		{ --f.mEvents.front().mDiagnostic.mAcceptedSteps; },
		[](auto &f)
		{ f.mEvents.front().mDiagnostic.mSource.clear(); },
		[](auto &f)
		{ f.mEvents.front().mDiagnostic.mCode.clear(); },
		[](auto &f)
		{ f.mEvents.front().mMetrics.front().mUnit.clear(); },
		[](auto &f)
		{ f.mEvents.front().mMetrics.front().mName.clear(); },
		[](auto &f)
		{ f.mEvents.front().mMetrics.back().mName = "tiny"; },
		[](auto &f)
		{ f.mEvents.front().mMetrics.front().mValue = Limits::infinity(); },
	};
	for (auto breakFrame : invalidFrames)
	{
		auto bad = Frame(1); // Apply every validation before filtering.
		breakFrame(bad);
		rejected(bad);
	}
	for (auto badText : {"\x80", "\xc0\xaf", "\xe0\x80\x80", "\xed\xa0\x80", "\xf0\x80\x80\x80", "\xf4\x90\x80\x80", "\xe2\x80", "\xf0\x28\x8c\x28"})
	{
		auto bad = Frame();
		bad.mEvents.front().mDiagnostic.mMessage = badText;
		rejected(bad);
	}
	MemoryVisualizationSink empty(1, Filter::All());
	empty.SetScene({1, {}, {}});
	Check(empty.Submit({}), "empty scene observation");
}

void Scopes()
{
	CapabilityConfig config;
	config.Add(MemoryVisualizationPlugin(1, Filter::All()));
	Dependencies deps;
	VisualizationSinkSlot().Declare(deps);
	auto  outer = config.Build(deps);
	auto &first = dynamic_cast<MemoryVisualizationSink &>(VisualizationSinkSlot().Get(outer));
	first.SetScene(Scene());
	{
		auto  inner = config.Build(deps);
		auto &second = dynamic_cast<MemoryVisualizationSink &>(VisualizationSinkSlot().Get(inner));
		second.SetScene(Scene());
		second.Submit(Frame(2));
		Check(first.GetFrames().empty() && second.GetFrames().front().mWorld == 2, "independent factories");
	}
	Check(first.Submit(Frame(1)), "surviving scope");
}

void Replace()
{
	const auto		&slot = VisualizationSinkSlot();
	CapabilityConfig defaults;
	defaults.Add(MemoryVisualizationPlugin(2, Filter::All()));
	auto		 experiment = defaults;
	Dependencies deps;
	slot.Declare(deps);
	auto							  original = experiment.Build(deps);
	std::vector<std::ostringstream *> streams;
	auto							  writer = JsonlVisualizationPlugin([&]
																		{
        auto stream = std::make_unique<std::ostringstream>();
        streams.push_back(stream.get());
        return stream; }, Filter::All());
	Reject<std::invalid_argument>([&]
								  { experiment.Add(writer); });
	experiment.Replace(writer);
	Reject<std::invalid_argument>([&]
								  { experiment.Replace(writer); });
	(void)experiment.Build({});
	Check(streams.empty(), "unrequested factory opened a stream");
	auto unchanged = defaults.Build(deps);
	for (auto *scope : {&unchanged, &original})
	{
		const auto &selection = scope->GetSelections().front();
		Check(selection.mSlot == "hibiki.visualization_sink" && selection.mImplementation == "hibiki.visualization.memory" && !selection.mReplaced, "original selection");
		Check(dynamic_cast<MemoryVisualizationSink *>(&slot.Get(*scope)) != nullptr, "original provider");
	}
	auto		trial = experiment.Build(deps);
	const auto &choice = trial.GetSelections().front();
	Check(choice.mImplementation == "hibiki.visualization.jsonl" && choice.mReplaced, "replacement selection");
	slot.Get(trial).SetScene(Scene());
	const auto sceneBytes = streams.at(0)->str();
	{
		auto second = experiment.Build(deps);
		slot.Get(second).SetScene(Scene());
		slot.Get(second).Submit(Frame(2));
		Check(streams.at(0)->str() == sceneBytes && streams.at(1)->str().size() > sceneBytes.size(), "independent outputs");
	}
	Check(slot.Get(trial).Submit(Frame()), "writer survived sibling scope");
	MemoryVisualizationSink borrowed(1, Filter::All());
	CapabilityConfig		external;
	external.Add(slot.Borrow("test.borrowed", borrowed));
	auto plugin = MakePlugin([](VisualizationSink &sink)
							 { sink.SetScene(Scene()); sink.Submit(Frame(1)); }, slot);
	{
		auto mounted = external.Mount(plugin);
	}
	Check(borrowed.GetFrames().front().mWorld == 1, "borrowed observer after mount");
}

class FailingBuffer final : public std::stringbuf
{
  public:
	enum class Mode
	{
		Good,
		Short,
		Flush,
		Throw
	};
	Mode mMode = Mode::Good;

  private:
	std::streamsize xsputn(const char *s, std::streamsize n) override
	{
		if (mMode == Mode::Throw)
			throw std::runtime_error("streambuf failure");
		return std::stringbuf::xsputn(s, mMode == Mode::Short ? n / 2 : n);
	}
	int sync() override { return mMode == Mode::Flush ? -1 : 0; }
};

void Io()
{
	Reject<std::invalid_argument>([]
								  { (void)JsonlVisualizationPlugin({}, Filter::All()); });
	Dependencies deps;
	VisualizationSinkSlot().Declare(deps);
	CapabilityConfig config;
	config.Add(JsonlVisualizationPlugin([]
										{ return std::unique_ptr<std::ostream>{}; }, Filter::All()));
	Reject<std::invalid_argument>([&]
								  { (void)config.Build(deps); });
	config.Replace(JsonlVisualizationPlugin([]
											{ return std::make_unique<std::ofstream>(""); }, Filter::All()));
	Reject<std::ios_base::failure>([&]
								   { (void)config.Build(deps); });
	for (auto mode : {FailingBuffer::Mode::Short, FailingBuffer::Mode::Flush, FailingBuffer::Mode::Throw})
	{
		FailingBuffer buf;
		std::ostream  out(&buf);
		if (mode == FailingBuffer::Mode::Throw)
			out.exceptions(std::ios::badbit);
		JsonlVisualizationSink sink(out, Filter::Only({0}));
		sink.SetScene(Scene());
		sink.Submit(Frame());
		const auto prefix = buf.str();
		buf.mMode = mode;
		Reject<std::ios_base::failure>([&]
									   { sink.Submit(Frame()); });
		auto tail = buf.str();
		Check(tail.starts_with(prefix) && prefix.ends_with('\n'), "previous records survived");
		buf.mMode = FailingBuffer::Mode::Good;
		out.clear();
		Reject<std::ios_base::failure>([&]
									   { sink.Submit(Frame(1)); });
		Reject<std::ios_base::failure>([&]
									   { sink.SetScene(Scene()); });
		Check(buf.str() == tail, "poisoned output wrote more bytes");
	}
	FailingBuffer		   buf;
	std::ostream		   out(&buf);
	JsonlVisualizationSink json(out, Filter::All());
	buf.mMode = FailingBuffer::Mode::Short;
	Reject<std::ios_base::failure>([&]
								   { json.SetScene(Scene()); });
	Reject<std::logic_error>([&]
							 { (void)json.GetScene(); });
	Reject<std::ios_base::failure>([&]
								   { json.SetScene(Scene()); });
}

void Boundary()
{
	SceneConfig config;
	config.mWorlds.push_back({WorldParameters{2}, {{10, 0, 0}}});
	auto runtime = CompileScene(config);
	runtime.Advance(1, StepBy{1});
	MemoryVisualizationSink sink(2, Filter::All());
	sink.SetScene({2, {"body"}, {}});
	const auto reports = runtime.AdvanceBatchWithReport(std::array<WorldIndex, 2>{1, 0}, AdvanceTo{0.5});
	for (const auto &report : reports)
	{
		const auto		   world = report.mAdvance.mWorld;
		const auto		   state = runtime.ReadState(world);
		VisualizationFrame f{world, state.mTime, state.mAcceptedSteps, {{"body", Transform{state.mPositions.at(0), {}}}}, {}, {}};
		if (report.mError)
			f.mEvents.push_back({*report.mError, {}});
		sink.Submit(f);
	}
	const auto &rejected = sink.GetFrames().front();
	const auto &accepted = sink.GetFrames().back();
	Check(rejected.mWorld == 1 && rejected.mTime == 1 && rejected.mPoses.front().mWorldFromEntity.GetPosition().mX == 12, "rejected world boundary");
	Check(accepted.mWorld == 0 && accepted.mTime == 0.5 && accepted.mPoses.front().mWorldFromEntity.GetPosition().mX == 0.5 && accepted.mEvents.empty(), "accepted world boundary");
	const auto &d = rejected.mEvents.at(0).mDiagnostic;
	const auto &expected = reports.front().mError.value();
	Check(d.mSource == expected.mSource && d.mCode == expected.mCode && d.mMessage == expected.mMessage, "runtime error preserved");
	std::ostringstream	   output;
	JsonlVisualizationSink json(output, Filter::All());
	json.SetScene(sink.GetScene());
	json.Submit(rejected);
	Check(output.str().find(R"("source":"world","code":"world.target_in_past","message":"The target precedes the last accepted World boundary.")") != std::string::npos, "exported boundary diagnostic");
}

class Comma final : public std::numpunct<char>
{
	char do_decimal_point() const override { return ','; }
};
void Fixture(std::ostream &output, bool minimal)
{
	JsonlVisualizationSink sink(output, Filter::All());
	if (minimal)
	{
		sink.SetScene({2, {"ball"}, {{"ball.surface", "ball", {}, Sphere(0.5)}}});
		sink.Submit({1, 0.25, 1, {{"ball", Transform{{1, 0, 0}, {}}}}, {}, {}});
	}
	else
	{
		sink.SetScene(Scene());
		auto frame = Frame();
		sink.Submit(frame);
		frame.mContacts.reset();
		frame.mEvents.clear();
		sink.Submit(frame);
		frame.mContacts.emplace();
		sink.Submit(frame);
	}
}
void Schema()
{
	std::ostringstream classic, localized;
	Fixture(classic, false);
	localized.imbue(std::locale(std::locale::classic(), new Comma));
	localized << std::hex << std::showpos << std::fixed;
	Fixture(localized, false);
	Check(localized.str() == classic.str(), "stream flags or locale changed encoding");
}
} // namespace

int main(int argc, char **argv)
{
	try
	{
		Check(argc >= 2, "case required");
		const std::string_view name = argv[1];
		if (name == "fixture" || name == "minimal")
		{
			Check(argc == 3, "fixture path required");
			std::ofstream out(argv[2], std::ios::binary);
			Fixture(out, name == "minimal");
			std::ostringstream memory;
			Fixture(memory, name == "minimal");
			out.close();
			std::ifstream	   file(argv[2], std::ios::binary);
			std::ostringstream readback;
			readback << file.rdbuf();
			Check(readback.str() == memory.str(), "file and memory encoding differ");
		}
		else
		{
			const std::map<std::string_view, void (*)()> cases{{"shape_validation", SceneShapeValidation}, {"mesh_snapshot", MeshSnapshot}, {"geometry", Geometry}, {"pose", Pose}, {"filter", Filters}, {"retention", Retention}, {"validation", Validation}, {"scopes", Scopes}, {"replace", Replace}, {"io", Io}, {"schema", Schema}, {"boundary", Boundary}};
			cases.at(name)();
		}
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
