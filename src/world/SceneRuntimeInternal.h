#pragma once

#include <HibikiPhysics/World.h>
#include <cmath>

namespace HibikiPhysics
{
class BatchScheduler;

namespace detail
{
struct WorldRecord
{
	const CompiledModel			  &mModel;
	const CompiledWorldParameters &mParameters;
	WorldState					   mState;
};

struct AdvanceCandidate
{
	AdvanceResult	  mResult;
	std::vector<Vec3> mPositions;
};

[[nodiscard]] inline bool IsFinitePoint(Vec3 inPoint) noexcept
{
	return std::isfinite(inPoint.mX) && std::isfinite(inPoint.mY) && std::isfinite(inPoint.mZ);
}

AdvanceCandidate PrepareAdvance(const WorldRecord &inWorld, WorldIndex inIndex, AdvanceRequest inRequest);
void			 CommitAdvance(WorldRecord &ioWorld, AdvanceCandidate &ioCandidate) noexcept;
} // namespace detail

struct SceneRuntime::Impl
{
	Impl(CompiledModel inModel, std::vector<CompiledWorldParameters> inParameters)
		: mModel(std::move(inModel)), mParameters(std::move(inParameters)) {}

	const CompiledModel						   mModel;
	const std::vector<CompiledWorldParameters> mParameters;
	std::unique_ptr<PluginContext>			   mContext;
	const BatchScheduler					  *mScheduler = nullptr;
	std::vector<detail::WorldRecord>		   mWorlds;

	[[nodiscard]] WorldIndex   ResolveIndex(WorldIndex inWorld) const;
	std::vector<AdvanceResult> AdvanceSelected(std::span<const WorldIndex> inSelection, AdvanceRequest inRequest);
};
} // namespace HibikiPhysics
