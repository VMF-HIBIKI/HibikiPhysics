#include <HibikiPhysics/SceneFormatAdapter.h>
#include "ImportDiagnostics.h"

namespace HibikiPhysics
{
namespace
{
std::string SlotName(std::string_view format)
{
	return "hibiki.scene.format." + std::string(format);
}
} // namespace
CapabilitySlot<const SceneFormatAdapter> SceneFormatAdapterSlot(std::string_view inFormat)
{
	return CapabilitySlot<const SceneFormatAdapter>(SlotName(inFormat));
}
CapabilityConfig DefaultSceneImportCapabilities()
{
	CapabilityConfig config;
	config.Add(UrdfSubsetAdapterPlugin());
	return config;
}
SceneImportResult ImportScene(const SceneImportSource &inSource, const CapabilityConfig &inConfig)
{
	SceneImportResult result;
	auto			 &report = result.mReport;
	auto			 &source = report.mProvenance;
	source.mSourceId = inSource.mSourceId;
	source.mFormat = inSource.mFormat;
	source.mSlot = SlotName(inSource.mFormat);
	const auto	 slot = SceneFormatAdapterSlot(inSource.mFormat);
	Dependencies dependencies;
	slot.Declare(dependencies);
	auto error = [&](ImportCode code, std::string reason)
	{
		SourceLocation location;
		location.mSourceId = source.mSourceId;
		detail::AppendDiagnostic(report.mDiagnostics, {code, ImportSeverity::Error, std::move(location), std::move(reason), "Rejected import", {}});
	};
	// Build returns a nonmovable scope by value. Construct it directly and limit exception
	// translation to binding/factory failures; decoder exceptions retain their own contract.
	std::unique_ptr<PluginContext> context;
	try
	{
		context.reset(new PluginContext(inConfig.Build(dependencies)));
	}
	catch (const std::logic_error &e)
	{
		error(ImportCode::UnavailableAdapter, source.mSlot + ": " + e.what());
		return result;
	}
	catch (const std::runtime_error &e)
	{
		error(ImportCode::UnavailableAdapter, source.mSlot + ": " + e.what());
		return result;
	}
	for (const auto &selection : context->GetSelections())
		if (selection.mSlot == source.mSlot)
		{
			source.mAdapterId = selection.mImplementation;
			source.mReplaced = selection.mReplaced;
		}
	const auto &adapter = slot.Get(*context);
	auto		info = adapter.GetInfo();
	source.mAdapterVersion = std::move(info.mVersion);
	source.mSubsetVersion = std::move(info.mSubsetVersion);
	source.mSubsetDescription = std::move(info.mDescription);
	source.mOptions = std::move(info.mOptions);
	auto decoded = adapter.Decode(inSource);
	source.mAssetName = decoded.mDraft ? decoded.mDraft->mName : decoded.mAssetName;
	try
	{
		for (auto &entry : decoded.mDiagnostics)
		{
			if (entry.mLocation.mSourceId.empty())
				entry.mLocation.mSourceId = source.mSourceId;
			if (entry.mFirstDefinition && entry.mFirstDefinition->mSourceId.empty())
				entry.mFirstDefinition->mSourceId = source.mSourceId;
			detail::AppendDiagnostic(report.mDiagnostics, std::move(entry));
		}
		if (report.HasErrors())
			return result;
		if (!decoded.mDraft)
		{
			error(ImportCode::InvalidDraft, "Adapter returned no draft");
			return result;
		}
		auto validated = ValidateScene(*decoded.mDraft, source);
		for (auto &entry : validated.mReport.mDiagnostics)
			detail::AppendDiagnostic(report.mDiagnostics, std::move(entry));
		result.mScene = std::move(validated.mScene);
	}
	catch (const detail::DiagnosticLimit &)
	{
	}
	return result;
}
SceneImportResult ImportScene(const SceneImportSource &inSource)
{
	return ImportScene(inSource, DefaultSceneImportCapabilities());
}
} // namespace HibikiPhysics
