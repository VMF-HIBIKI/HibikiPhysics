#include <HibikiPhysics/Scene.h>
#include <HibikiPhysics/VisualizationSinks.h>
#include <array>
#include <fstream>
#include <iostream>
#include <sstream>
#ifdef _WIN32
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#endif

namespace
{
using namespace HibikiPhysics;

void Observe(VisualizationSink &ioSink, const SceneRuntime &inScene, WorldIndex inWorld, const std::optional<RuntimeDiagnostic> &inError = {})
{
	const auto		   state = inScene.ReadState(inWorld);
	VisualizationFrame frame{inWorld, state.mTime, state.mAcceptedSteps, {{"ball", Transform{state.mPositions.at(0), Quat{}}}}, std::nullopt, {}};
	if (inError)
		frame.mEvents.push_back({*inError, {}});
	ioSink.Submit(frame);
}

void Capture(VisualizationSink &ioSink)
{
	SceneConfig config;
	config.mWorlds.push_back(WorldConfig{WorldParameters{2.0}, {Vec3{10, 0, 0}}});
	auto scene = CompileScene(config);
	ioSink.SetScene({scene.GetWorldCount(), {"ball"}, {{"ball.surface", "ball", {}, Sphere(0.5)}}});
	const std::array<WorldIndex, 2> worlds{0, 1};
	for (auto world : worlds)
		Observe(ioSink, scene, world);
	for (const auto &report : scene.AdvanceBatchWithReport(worlds, StepBy{0.5}))
		Observe(ioSink, scene, report.mAdvance.mWorld, report.mError);
}
} // namespace

int main(int argc, char **argv)
{
	using namespace HibikiPhysics;
	try
	{
		if (argc > 2)
			throw std::invalid_argument("usage: hibiki_visualization_example [output.jsonl]");
		std::ostringstream	   output;
		JsonlVisualizationSink buffered(output, VisualizationWorldFilter::Only({1}));
		CapabilityConfig	   config;
		if (argc == 2)
			config.Add(JsonlVisualizationPlugin([path = std::string(argv[1])]
												{ return std::make_unique<std::ofstream>(path, std::ios::binary | std::ios::out | std::ios::trunc); }, VisualizationWorldFilter::Only({1})));
		else
			config.Add(VisualizationSinkSlot().Borrow("example.jsonl", buffered));
		auto observer = MakePlugin(Capture, VisualizationSinkSlot());
		auto scope = config.Mount(observer);
		if (argc == 1)
		{
#ifdef _WIN32
			// Preserve the JSONL line endings when stdout is redirected.
			if (_setmode(_fileno(stdout), _O_BINARY) == -1)
				throw std::ios_base::failure("cannot select binary stdout");
#endif
			std::cout.exceptions(std::ios::badbit | std::ios::failbit);
			std::cout << output.str() << std::flush;
		}
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
