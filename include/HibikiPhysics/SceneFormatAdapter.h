#pragma once

#include <HibikiPhysics/IntermediateScene.h>
#include <HibikiPhysics/Plugin.h>

namespace HibikiPhysics
{
// All views are borrowed for the duration of one synchronous import.
struct SceneImportSource
{
	std::string_view mFormat, mSourceId, mText;
};
struct SceneDecodeResult
{
	std::optional<SceneDraft>	  mDraft;
	std::vector<ImportDiagnostic> mDiagnostics;
	std::string					  mAssetName;
};
struct SceneAdapterInfo
{
	std::string mVersion, mSubsetVersion, mDescription, mOptions;
};
class SceneFormatAdapter
{
  public:
	virtual ~SceneFormatAdapter() = default;
	[[nodiscard]] virtual SceneAdapterInfo	GetInfo() const = 0;
	[[nodiscard]] virtual SceneDecodeResult Decode(const SceneImportSource &inSource) const = 0;
};
[[nodiscard]] CapabilitySlot<const SceneFormatAdapter> SceneFormatAdapterSlot(std::string_view inFormat);
[[nodiscard]] CapabilityRegistration				   UrdfSubsetAdapterPlugin();
[[nodiscard]] CapabilityConfig						   DefaultSceneImportCapabilities();
[[nodiscard]] SceneImportResult						   ImportScene(const SceneImportSource &inSource, const CapabilityConfig &inConfig);
[[nodiscard]] SceneImportResult						   ImportScene(const SceneImportSource &inSource);
} // namespace HibikiPhysics
