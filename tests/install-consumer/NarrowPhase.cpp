#include <HibikiPhysics/FilteredSpatialIndex.h>
#include <HibikiPhysics/Geometry.h>
#include <HibikiPhysics/NarrowPhase.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace
{
using namespace HibikiPhysics;
using Kind = NarrowShapeKind;
using Pair = std::pair<std::size_t, std::size_t>;
using Pairs = std::vector<Pair>;

void Check(bool inCondition, const char *inMessage)
{
	if (!inCondition)
		throw std::logic_error(inMessage);
}

template <class Error, class Action>
void ExpectError(Action inAction)
{
	try
	{
		inAction();
	}
	catch (const Error &)
	{
		return;
	}
	throw std::logic_error("Expected exception");
}

AABB Expand(const AABB &inBounds, double inMargin)
{
	if (inMargin == 0)
		return inBounds;
	auto		 low = inBounds.GetMin(), high = inBounds.GetMax();
	const double infinity = std::numeric_limits<double>::infinity();
	for (std::size_t i = 0; i < 3; ++i)
	{
		low[i] = std::nextafter(low[i] - inMargin, -infinity);
		high[i] = std::nextafter(high[i] + inMargin, infinity);
		Check(std::isfinite(low[i]) && std::isfinite(high[i]), "finite expanded bounds");
	}
	return {low, high};
}

void Pipeline()
{
	const Sphere									sphere{1};
	const Box										box{{1, 1, 1}};
	const Capsule									capsule{0.5, 0.25};
	const HalfSpace									ground;
	const std::array<NarrowPhaseShape, 11>			scene{{{133, std::cref(sphere), {{50, 0, -5}, {}}},
														   {92, std::cref(sphere), {{21.5, 1.5, 2}, {}}},
														   {5, std::cref(sphere), {{1.5, 0, 2}, {}}},
														   {70, std::cref(box), {{30, 0, 4}, {}}},
														   {103, std::cref(sphere), {{12.0625, 0, 2}, {}}},
														   {200, std::cref(ground)},
														   {41, std::cref(sphere), {{0, 0, 1.75}, {}}, {{0, 0, 0.25}, {}}},
														   {21, std::cref(sphere), {{20, 0, 2}, {}}},
														   {9, std::cref(capsule), {{0, 0, 2}, {}}},
														   {74, std::cref(box), {{32.08, 2.08, 4}, {}}},
														   {31, std::cref(sphere), {{10, 0, 2}, {}}}}};
	std::map<std::size_t, const NarrowPhaseShape *> byId;
	for (const auto &shape : scene)
		byId.emplace(shape.mId, &shape);
	const auto metadata = [](std::size_t inId) -> SpatialMetadata
	{ return {inId == 5 ? 41 : inId, inId == 200 ? 2u : 1u}; };
	const SpatialPairPredicate accept = [](const SpatialMetadata &inA, const SpatialMetadata &inB)
	{ return inA.mOwner != inB.mOwner && inA.mCategory <= inB.mCategory; };

	auto pipeline = MakePlugin([&](const GeometryLibrary &inGeometry, const SpatialOverlapProvider &inOverlap,
								   const FilteredSpatialProvider &inFiltered, const NarrowPhaseProvider &inNarrow)
							   {
			for (const double margin : {0.0, 0.10})
			{
				std::vector<SpatialEntry> finite;
				std::vector<TaggedSpatialEntry> tagged;
				for (const NarrowPhaseShape &shape : scene)
				{
					if (shape.mId == 200)
						continue;
					const Transform world = shape.mWorldFromBody * shape.mBodyFromShape;
					const AABB bounds = std::visit([&]<class Shape>(std::reference_wrapper<const Shape> inRef) -> AABB
					{
						if constexpr (std::is_same_v<Shape, Sphere> || std::is_same_v<Shape, Box> || std::is_same_v<Shape, Capsule>)
							return inGeometry.WorldBounds(inRef.get(), world);
						else
							throw std::logic_error("Expected a finite fixture shape");
					}, shape.mShape);
					finite.push_back({shape.mId, Expand(bounds, margin)});
					tagged.push_back({finite.back(), metadata(shape.mId)});
				}
				const auto all = inOverlap.Build(finite)->OverlapPairs();
				SpatialFilterStats stats;
				const auto filtered = inFiltered.Build(tagged)->FilteredPairs(accept, stats);

				const auto testPairs = [&](Pairs inCandidates, bool inApplyFilter)
				{
					Check(std::ranges::find(inCandidates, Pair{21, 92}) != inCandidates.end(), "expected AABB false positive");
					Check((std::ranges::find(inCandidates, Pair{31, 103}) != inCandidates.end()) == (margin > 0), "margin candidate");
					if (margin > 0)
						Check(std::ranges::find(inCandidates, Pair{70, 74}) != inCandidates.end(), "expected diagonal box candidate");
					for (const auto &entry : finite)
					{
						const Pair p = std::minmax(entry.mId, std::size_t{200});
						if (!inApplyFilter || accept(metadata(p.first), metadata(p.second)))
							inCandidates.push_back(p);
					}

					Pairs contacts, unsupported;
					const auto query = [&](const Pair &inPair)
					{
						const NarrowPhaseShape &a = *byId.at(inPair.first), &b = *byId.at(inPair.second);
						if (!inNarrow.Supports(KindOf(a.mShape), KindOf(b.mShape)))
							return false;
						return inNarrow.Generate({a, b, margin}).mCount > 0;
					};
					for (const Pair &pair : inCandidates)
					{
						const auto &a = *byId.at(pair.first), &b = *byId.at(pair.second);
						if (!inNarrow.Supports(KindOf(a.mShape), KindOf(b.mShape)))
							unsupported.push_back(pair);
						else if (query(pair))
							contacts.push_back(pair);
					}
					std::ranges::sort(contacts);
					Check(std::ranges::find(unsupported, Pair{9, 41}) != unsupported.end(), "unsupported pair reported separately");
					Pairs direct;
					for (const auto &[a, unusedA] : byId)
						for (const auto &[b, unusedB] : byId)
							if (a < b && (!inApplyFilter || accept(metadata(a), metadata(b))) && query({a, b}))
								direct.emplace_back(a, b);
					Check(contacts == direct, "indexed contacts match all-pairs queries");

					Pairs expected{{133, 200}};
					if (!inApplyFilter)
						expected.emplace_back(5, 41);
					if (margin > 0)
						expected.emplace_back(31, 103);
					std::ranges::sort(expected);
					Check(contacts == expected, "expected true, filtered and speculative contacts");
					const auto deep = inNarrow.Generate({*byId.at(133), *byId.at(200), margin});
					Check(deep.mCount == 1 && deep.mPoints[0].mSignedGap == -6, "one-sided ground below finite broadphase bounds");
				};
				testPairs(all, false);
				testPairs(filtered, true);
			} },
							   GeometryLibrarySlot(), SpatialOverlapSlot(), FilteredSpatialSlot(), NarrowPhaseSlot());

	CapabilityConfig config;
	config.Add(GeometryLibraryPlugin());
	config.Add(CpuSpatialOverlapPlugin());
	config.Add(FilteredMortonPlugin());
	config.Add(CpuNarrowPhasePlugin());
	const auto scope = config.Mount(pipeline);
}

class TestProvider final : public NarrowPhaseProvider
{
  public:
	explicit TestProvider(std::size_t inCount) : mCount(inCount) {}

	bool Supports(Kind inA, Kind inB) const noexcept override { return inA == Kind::Sphere && inB == Kind::Sphere; }

  private:
	ContactManifold GenerateSupported(const NarrowPhaseQuery &inQuery) const override
	{
		Check(inQuery.mA.mId < inQuery.mB.mId, "custom provider receives canonical order");
		ContactManifold result;
		result.mCount = mCount;
		result.mNormal = {-1, 0, 0};
		result.mPoints[0] = {{1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {-1, 0, 0}, 0, 72};
		return result;
	}

	std::size_t mCount;
};

void PluginSelection()
{
	const Sphere		   sphere{1};
	const Box			   box{{1, 1, 1}};
	const NarrowPhaseShape a{5, std::cref(sphere)}, b{20, std::cref(sphere), {{2, 0, 0}, {}}};
	const NarrowPhaseQuery sphereBox{a, {93, std::cref(box)}};
	ContactManifold		   contact;
	bool				   invoked = false;
	auto				   consumer = MakePlugin([&](const NarrowPhaseProvider &inProvider)
												 { invoked = true; contact = inProvider.Generate({b, a}); }, NarrowPhaseSlot());

	CapabilityConfig defaults;
	ExpectError<std::invalid_argument>([&]
									   { (void)defaults.Mount(consumer); });
	Check(!invoked, "missing binding fails before consumer call");
	defaults.Add(CpuNarrowPhasePlugin());
	const auto	first = defaults.Mount(consumer), second = defaults.Mount(consumer);
	const auto &base = NarrowPhaseSlot().Get(*first);
	Check(&base != &NarrowPhaseSlot().Get(*second), "factory creates a provider per scope");
	Check(base.Generate(sphereBox).mCount == 1, "CPU sphere-box support");
	Check(contact.mCount == 1 && contact.mPoints[0].mFeatureId != 72, "original provider result");

	TestProvider replacement(1);
	auto		 variant = defaults;
	variant.Replace(NarrowPhaseSlot().Borrow("test.sphere", replacement));
	const auto alternative = variant.Mount(consumer);
	Check(&NarrowPhaseSlot().Get(*alternative) == &replacement, "replacement is scoped");
	Check(contact.mCount == 1 && contact.mPoints[0].mFeatureId == 72 && contact.mNormal.mX == 1, "replacement and caller order");
	Check(contact.mPoints[0].mLocalAnchorA.mX == -1 && contact.mTangent1.mY == 1 && contact.mTangent2.mZ == 1,
		  "entry point swaps anchors and creates the tangent frame");
	Check(!replacement.Supports(Kind::Sphere, Kind::Box) && base.Generate(sphereBox).mCount == 1, "original scope unchanged");
	ExpectError<std::invalid_argument>([&]
									   { (void)replacement.Generate(sphereBox); });
	const auto baseline = first->GetSelections(), selection = alternative->GetSelections();
	Check(baseline.size() == 1 && baseline[0].mImplementation == "hibiki.cpu.narrow_phase" && !baseline[0].mReplaced, "CPU selection record");
	Check(selection.size() == 1 && selection[0].mImplementation == "test.sphere" && selection[0].mReplaced, "replacement selection record");

	const TestProvider invalid(5);
	ExpectError<std::logic_error>([&]
								  { (void)invalid.Generate({a, b}); });
}
} // namespace

int main(int inArgc, char **inArgv)
{
	try
	{
		if (inArgc == 2 && std::string_view(inArgv[1]) == "pipeline")
			Pipeline();
		else if (inArgc == 2 && std::string_view(inArgv[1]) == "plugin")
			PluginSelection();
		else
			return 2;
	}
	catch (const std::exception &error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
	return 0;
}
