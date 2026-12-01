#include <HibikiPhysics/NarrowPhase.h>

using namespace HibikiPhysics;

int main()
{
	const Box			   box{{1, 1, 0.5}};
	const HalfSpace		   floor;
	const NarrowPhaseQuery query{{10, std::cref(box), Transform({0, 0, 0.75}, {}), Transform({0, 0, -0.5}, {})},
								 {20, std::cref(floor)}};
	bool				   ok = false;
	auto				   example = MakePlugin([&](const NarrowPhaseProvider &inProvider)
												{
			const auto result = inProvider.Generate(query);
			ok = result.mCount == 4 && result.mNormal.mZ == 1;
			for (std::size_t i = 0; i < result.mCount; ++i)
				ok = ok && result.mPoints[i].mSignedGap == -0.25; }, NarrowPhaseSlot());
	CapabilityConfig	   config;
	config.Add(CpuNarrowPhasePlugin());
	const auto scope = config.Mount(example);
	return ok ? 0 : 1;
}
