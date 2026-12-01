#include <HibikiPhysics/ContactCacheProtocol.h>
#include <limits>
#include <stdexcept>

namespace
{
using namespace HibikiPhysics;

void Check(bool inCondition, const char *inMessage)
{
	if (!inCondition)
		throw std::logic_error(inMessage);
}

template <class Error = std::invalid_argument, class Run>
void ExpectError(Run inRun)
{
	try
	{
		inRun();
	}
	catch (const Error &)
	{
		return;
	}
	throw std::logic_error("Expected an exception");
}

struct Probe final : ContactCacheProvider
{
	explicit Probe(int &ioDestructions) : mDestructions(ioDestructions) {}
	~Probe() override { ++mDestructions; }
	int								  &mDestructions;
	mutable int						   mReads{};
	int								   mWrites{}, mResets{};
	mutable ContactHistoryKey		   mReadKey{};
	ContactHistoryKey				   mWriteKey{};
	ContactHistoryEntry				   mEntry{};
	std::optional<ContactHistoryEntry> OnFind(const ContactHistoryKey &inKey) const override
	{
		++mReads;
		mReadKey = inKey;
		return mEntry;
	}
	void OnStore(const ContactHistoryKey &inKey, const ContactHistoryEntry &inEntry) override
	{
		++mWrites;
		mWriteKey = inKey;
		mEntry = inEntry;
	}
	void OnReset() noexcept override { ++mResets; }
};

void CheckInvalidInputs(Probe &ioProbe, ContactHistoryKey inKey, ContactHistoryEntry inEntry)
{
	const auto reads = ioProbe.mReads;
	const auto writes = ioProbe.mWrites;
	for (auto key : {ContactHistoryKey{7, 1, 0}, ContactHistoryKey{3, 3, 1}})
	{
		ExpectError([&]
					{ (void)ioProbe.Find(key); });
		ExpectError([&]
					{ ioProbe.Store(key, inEntry); });
	}
	auto invalid = [&](auto change)
	{
		auto entry = inEntry;
		change(entry);
		ExpectError([&]
					{ ioProbe.Store(inKey, entry); });
	};
	invalid([](auto &e)
			{ e.mFirstSeenStep = e.mLastSeenStep + 1; });
	invalid([](auto &e)
			{ e.mP0.mY = std::numeric_limits<double>::quiet_NaN(); });
	invalid([](auto &e)
			{ e.mLambda[1] = std::numeric_limits<double>::infinity(); });
	invalid([](auto &e)
			{ (*e.mTangentBasis)[1].mX = std::numeric_limits<double>::quiet_NaN(); });
	invalid([](auto &e)
			{ (*e.mTangentBasis)[0].mX = std::numeric_limits<double>::max(); });
	invalid([](auto &e)
			{ (*e.mTangentBasis)[0] = (*e.mTangentBasis)[1]; });
	invalid([](auto &e)
			{ (*e.mTangentBasis)[1] = {}; });
	Check(ioProbe.mReads == reads && ioProbe.mWrites == writes, "invalid input reached provider");
}

void CheckProtocol()
{
	constexpr auto max = std::numeric_limits<std::uint64_t>::max();
	const auto	   key = MakeContactHistoryKey(max, 0, max);
	Check(key == ContactHistoryKey{0, max, max} && key == MakeContactHistoryKey(0, max, max), "ordered identity");
	Check(key != MakeContactHistoryKey(1, max, max) && key != MakeContactHistoryKey(0, max, 0), "identity fields");
	ExpectError([]
				{ (void)MakeContactHistoryKey(0, 0, 0); });

	int				 destructions = 0;
	Probe			 probe(destructions);
	const auto		&slot = ContactCacheSlot();
	CapabilityConfig defaults;
	defaults.Add(NullContactCachePlugin());
	auto experiment = defaults;
	experiment.Replace(slot.Borrow("probe", probe));
	ContactHistoryEntry entry{{2, -3, 5}, {-2, 8}, std::array<Vec3, 2>{{{0, 0, -1}, {1, 0, 0}}}, 3, 7};
	auto				plugin = MakePlugin([](ContactCacheProvider &) {}, slot);
	auto				original = defaults.Mount(plugin);
	auto				alternative = experiment.Mount(plugin);
	auto				checkSelection = [](const PluginContext &ctx, std::string_view name, bool replaced)
	{
		const auto choices = ctx.GetSelections();
		Check(choices.size() == 1 && choices[0].mSlot == "hibiki.contact_cache" && choices[0].mImplementation == name && choices[0].mReplaced == replaced, "selection metadata");
	};
	checkSelection(*original, "hibiki.null_contact_cache", false);
	checkSelection(*alternative, "probe", true);
	auto &empty = slot.Get(*original);
	Check(!empty.Find(key), "empty before store");
	empty.Store(key, entry);
	Check(!empty.Find(key), "empty after store");
	empty.Reset();
	empty.Reset();
	Check(!empty.Find(key), "empty after resets");

	auto &cache = slot.Get(*alternative);
	cache.Store(key, entry);
	auto readKey = MakeContactHistoryKey(0, max, 1);
	auto hit = cache.Find(readKey);
	cache.Reset();
	alternative.reset();
	Check(destructions == 0 && probe.mReads == 1 && probe.mWrites == 1 && probe.mResets == 1 && probe.mWriteKey == key && probe.mReadKey == readKey, "borrowed provider dispatch and lifetime");
	Check(hit && hit->mP0.mX == 2 && hit->mP0.mY == -3 && hit->mP0.mZ == 5 && hit->mLambda == entry.mLambda && hit->mFirstSeenStep == 3 && hit->mLastSeenStep == 7, "entry round trip");
	Check(hit->mTangentBasis.has_value(), "missing basis");
	for (std::size_t i = 0; i < 2; ++i)
	{
		auto axis = (*hit->mTangentBasis)[i];
		auto expected = (*entry.mTangentBasis)[i];
		Check(axis.mX == expected.mX && axis.mY == expected.mY && axis.mZ == expected.mZ, "basis round trip");
	}
	CheckInvalidInputs(probe, key, entry);
	entry.mTangentBasis.reset();
	entry.mFirstSeenStep = entry.mLastSeenStep;
	probe.Store(key, entry);
	probe.Store(key, entry);
	Check(probe.mWrites == 3 && !probe.mEntry.mTangentBasis, "repeated same-step write without basis");
}

void CheckFactories()
{
	const auto		&slot = ContactCacheSlot();
	int				 mounts = 0, constructions = 0, destructions = 0;
	auto			 plugin = MakePlugin([&](ContactCacheProvider &)
										 { ++mounts; }, slot);
	CapabilityConfig config;
	ExpectError([&]
				{ (void)config.Mount(plugin); });
	ExpectError([&]
				{ config.Replace(NullContactCachePlugin()); });
	config.Add(NullContactCachePlugin());
	ExpectError([&]
				{ config.Add(NullContactCachePlugin()); });
	int unrelated = 0;
	ExpectError([&]
				{ config.Replace(CapabilitySlot<int>("hibiki.contact_cache").Borrow("wrong", unrelated)); });
	auto broken = config;
	broken.Replace(slot.Factory("broken", []
								{ return std::unique_ptr<Probe>{}; }));
	ExpectError<std::runtime_error>([&]
									{ (void)broken.Mount(plugin); });
	Check(mounts == 0, "callback ran on failed mount");
	config.Replace(slot.Factory("owned", [&]
								{
++constructions;
return std::make_unique<Probe>(destructions); }));
	ExpectError([&]
				{ config.Replace(NullContactCachePlugin()); });
	(void)config.Build({});
	Check(constructions == 0, "unrequested factory ran");
	auto first = config.Mount(plugin);
	auto second = config.Mount(plugin);
	Check(constructions == 2 && &slot.Get(*first) != &slot.Get(*second), "distinct owned providers");
	first.reset();
	auto &survivor = static_cast<Probe &>(slot.Get(*second));
	survivor.Reset();
	Check(destructions == 1 && survivor.mResets == 1, "independent owned scope");
	second.reset();
	Check(destructions == 2, "owned provider destruction");
}
} // namespace

int main()
{
	CheckProtocol();
	CheckFactories();
}
