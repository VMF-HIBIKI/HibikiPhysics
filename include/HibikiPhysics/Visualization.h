#pragma once

#include <HibikiPhysics/World.h>
#include <HibikiPhysics/AnalyticShapes.h>
#include <HibikiPhysics/DiscreteShapes.h>
#include <HibikiPhysics/Math.h>
#include <HibikiPhysics/Plugin.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace HibikiPhysics
{
using VisualizationShape = std::variant<Sphere, Box, Plane, HalfSpace, Capsule, Cylinder, TriangleMesh>;

struct VisualizationGeometry
{
	std::string		   mId, mEntity;
	Transform		   mEntityFromGeometry;
	VisualizationShape mShape;
};

struct VisualizationScene
{
	std::size_t						   mWorldCount = 0;
	std::vector<std::string>		   mEntities;
	std::vector<VisualizationGeometry> mGeometry;
};

struct VisualizationPose
{
	std::string mEntity;
	Transform	mWorldFromEntity;
};

struct VisualizationContact
{
	std::string mEntityA, mEntityB;
	// World-space witness on A (m), unit normal from B toward A, signed gap (m).
	Vec3					   mPoint, mNormal;
	double					   mGap = 0;
	std::optional<Vec3>		   mTangentForce; // World-space force on A (N).
	std::optional<std::string> mState;
};

struct VisualizationMetric
{
	std::string mName, mUnit;
	double		mValue = 0;
};

struct VisualizationEvent
{
	RuntimeDiagnostic				 mDiagnostic;
	std::vector<VisualizationMetric> mMetrics;
};

struct VisualizationFrame
{
	WorldIndex					   mWorld = 0;
	double						   mTime = 0;
	std::uint64_t				   mAcceptedSteps = 0;
	std::vector<VisualizationPose> mPoses;
	// A disengaged value means contacts were not sampled at this boundary.
	std::optional<std::vector<VisualizationContact>> mContacts;
	std::vector<VisualizationEvent>					 mEvents;
};

class VisualizationWorldFilter
{
  public:
	[[nodiscard]] static VisualizationWorldFilter All();
	[[nodiscard]] static VisualizationWorldFilter Only(std::vector<WorldIndex> inWorlds);
	[[nodiscard]] bool							  Includes(WorldIndex inWorld) const noexcept;

  private:
	friend class VisualizationSink;
	explicit VisualizationWorldFilter(std::vector<WorldIndex> inWorlds);
	std::vector<WorldIndex> mWorlds;
};

// Serialize access to each sink. Callbacks borrow their arguments only for the
// duration of the call and must not reenter the sink.
class VisualizationSink
{
  public:
	virtual ~VisualizationSink();
	VisualizationSink(const VisualizationSink &) = delete;
	VisualizationSink &operator=(const VisualizationSink &) = delete;
	VisualizationSink(VisualizationSink &&) = delete;
	VisualizationSink &operator=(VisualizationSink &&) = delete;

	void									SetScene(const VisualizationScene &inScene);
	[[nodiscard]] const VisualizationScene &GetScene() const;
	// Validates even unselected frames. Returns true when delivered.
	bool Submit(const VisualizationFrame &inFrame);

  protected:
	explicit VisualizationSink(VisualizationWorldFilter inFilter);
	// A partial write makes this destination unusable, including for filtered frames.
	[[noreturn]] void FailOutput();
	virtual void	  OnScene(const VisualizationScene &inScene) = 0;
	virtual void	  OnFrame(const VisualizationFrame &inFrame) = 0;

  private:
	struct RegisteredScene;
	VisualizationWorldFilter			   mFilter;
	std::unique_ptr<const RegisteredScene> mScene;
	bool								   mOutputFailed = false;
};
[[nodiscard]] const CapabilitySlot<VisualizationSink> &VisualizationSinkSlot();
} // namespace HibikiPhysics
