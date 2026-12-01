#pragma once

#include <HibikiPhysics/IntermediateScene.h>
#include <algorithm>
#include <utility>

namespace HibikiPhysics::detail
{
inline constexpr std::size_t MaxDiagnostics = 128;
// Used only inside an import operation to stop immediately at the diagnostic budget.
struct DiagnosticLimit
{
};
inline void AppendDiagnostic(std::vector<ImportDiagnostic> &ioEntries, ImportDiagnostic inDiagnostic)
{
	if (ioEntries.size() == MaxDiagnostics)
	{
		ioEntries.back() = {ImportCode::DiagnosticLimitReached, ImportSeverity::Error, std::move(inDiagnostic.mLocation), "Import diagnostic limit reached", "Stopped import", {}};
		throw DiagnosticLimit{};
	}
	ioEntries.push_back(std::move(inDiagnostic));
}
inline bool XmlSpace(char inChar)
{
	return inChar == ' ' || inChar == '\t' || inChar == '\r' || inChar == '\n';
}

// Within each phase use original byte positions when available. Native drafts
// with only logical paths retain declaration order. Keep the truncation marker last.
inline void OrderDiagnostics(std::vector<ImportDiagnostic> &entries)
{
	auto end = entries.end();
	if (!entries.empty() && entries.back().mCode == ImportCode::DiagnosticLimitReached)
		--end;
	if (std::all_of(entries.begin(), end, [](const auto &entry)
					{ return entry.mLocation.mOffset.has_value(); }))
		std::stable_sort(entries.begin(), end, [](const auto &a, const auto &b)
						 { return a.mLocation.mOffset < b.mLocation.mOffset; });
}
} // namespace HibikiPhysics::detail
