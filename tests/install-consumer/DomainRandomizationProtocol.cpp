#include <HibikiPhysics/DomainRandomizationProtocol.h>
#include <HibikiPhysics/Scene.h>
#include <limits>
#include <stdexcept>
#include <string>

namespace
{
using namespace HibikiPhysics;
using Id = DomainParameterId;

void Check(bool inCondition, const char *inMessage)
{
	if (!inCondition)
		throw std::runtime_error(inMessage);
}

template <class Operation>
void Rejects(Operation inOperation, const std::string &inDiagnostic)
{
	try
	{
		inOperation();
	}
	catch (const std::invalid_argument &error)
	{
		Check(std::string(error.what()).find(inDiagnostic) != std::string::npos, error.what());
		return;
	}
	throw std::runtime_error("Expected invalid_argument: " + inDiagnostic);
}

class FixedProvider final : public DomainRandomizationProvider
{
  public:
	FixedProvider(int &ioCreated, int &ioDestroyed) : mDestroyed(ioDestroyed) { ++ioCreated; }
	~FixedProvider() override { ++mDestroyed; }

  private:
	int									&mDestroyed;
	std::vector<DomainParameterOverride> DoResolve(const DomainRandomizationRequest &inRequest) const override
	{
		return {{Id::InitialPosition, 7, Vec3{1, 2, 3}}, {Id::VelocityScale, 0, -2.0}, {Id::InitialPosition, 0, Vec3{static_cast<double>(inRequest.mWorldIndex), 0, -1}}};
	}
};

class TableProvider final : public DomainRandomizationProvider
{
  public:
	std::vector<DomainParameterOverride> mTable;

  private:
	std::vector<DomainParameterOverride> DoResolve(const DomainRandomizationRequest &) const override { return mTable; }
};

void CheckReplay(const DomainRandomizationResult &inResult, const DomainRandomizationRequest &inRequest)
{
	const auto &r = inResult.mReplay;
	Check(r.mMasterSeed == inRequest.mMasterSeed && r.mWorldIndex == inRequest.mWorldIndex && r.mConfigFingerprint == inRequest.mConfigFingerprint, "Replay fields changed");
}

void CheckTable(const DomainRandomizationResult &inResult, const DomainRandomizationRequest &inRequest)
{
	CheckReplay(inResult, inRequest);
	const auto &t = inResult.mOverrides;
	Check(t.size() == 3, "Expected three overrides");
	Check(t[0].mParameter == Id::VelocityScale && t[0].mElementIndex == 0 && std::get<double>(t[0].mValue) == -2.0, "VelocityScale changed");
	Check(t[1].mParameter == Id::InitialPosition && t[1].mElementIndex == 0 && t[2].mParameter == Id::InitialPosition && t[2].mElementIndex == 7, "Position keys changed");
	const auto a = std::get<Vec3>(t[1].mValue);
	const auto b = std::get<Vec3>(t[2].mValue);
	Check(a.mX == static_cast<double>(inRequest.mWorldIndex) && a.mY == 0 && a.mZ == -1 && b.mX == 1 && b.mY == 2 && b.mZ == 3, "Positions changed");
}

void CheckBorrow(const Dependencies &inDeps)
{
	TableProvider					 provider;
	const auto						&slot = DomainRandomizationSlot();
	const DomainRandomizationRequest request{42, 13, 0};
	{
		CapabilityConfig config;
		config.Add(slot.Borrow("borrowed", provider));
		const auto	owner = config.Build(inDeps);
		const auto &bound = slot.Get(owner);
		Check(&bound == &provider, "Borrowed instance changed");
		for (const auto &entry : std::vector<DomainParameterOverride>{
				 {Id::VelocityScale, 0, Vec3{}}, {Id::InitialPosition, 1, 0.0}, {static_cast<Id>(99), 0, 0.0}, {Id::VelocityScale, 1, 0.0}, {Id::VelocityScale, 0, std::numeric_limits<double>::quiet_NaN()}, {Id::InitialPosition, 4, Vec3{0, std::numeric_limits<double>::infinity(), 0}}})
		{
			provider.mTable = {entry};
			Rejects([&]
					{ (void)bound.Resolve(request); }, "World 13, parameter " + std::to_string(static_cast<std::uint32_t>(entry.mParameter)) + ", element " + std::to_string(entry.mElementIndex));
		}
		provider.mTable = {{Id::VelocityScale, 0, 0.0}, {Id::VelocityScale, 0, -1.0}};
		Rejects([&]
				{ (void)bound.Resolve(request); }, "Duplicate override for World 13, parameter 1, element 0");
	}
	provider.mTable.resize(1);
	Check(provider.Resolve(request).mOverrides.size() == 1, "Borrowed provider failed after context destruction");
}
} // namespace

int main()
{
	using namespace HibikiPhysics;
	const auto	&slot = DomainRandomizationSlot();
	Dependencies deps;
	slot.Declare(deps);
	CheckBorrow(deps);
	CapabilityConfig empty;
	Rejects([&]
			{ empty.Replace(IdentityDomainRandomizationPlugin()); }, "Missing default");
	Rejects([&]
			{ (void)empty.Build(deps); }, "Missing plugin binding");
	const auto defaults = DefaultSceneCapabilities();
	auto	   trial = defaults;
	const auto original = trial.Build(deps);
	Rejects([&]
			{ trial.Add(IdentityDomainRandomizationPlugin()); }, "Capability already registered");
	int created = 0, destroyed = 0;
	Rejects([&]
			{ trial.Replace({"hibiki.domain_randomization", "wrong", created}); }, "Incompatible replacement type");
	trial.Replace(slot.Factory("fixed", [&]
							   { return std::make_unique<FixedProvider>(created, destroyed); }));
	Rejects([&]
			{ trial.Replace(IdentityDomainRandomizationPlugin()); }, "Conflicting replacements");
	(void)trial.Build({});
	Check(created == 0, "Unrequested provider constructed");
	const DomainRandomizationRequest a{0, 0, 14695981039346656037ULL}, b{UINT64_MAX, 2, 0}, c{0, 1, 17};
	DomainRandomizationResult		 retained;
	{
		const auto first = trial.Build(deps);
		{
			const auto second = trial.Build(deps);
			Check(created == 2 && destroyed == 0 && &slot.Get(first) != &slot.Get(second), "Factories must create separate instances");
			const auto unchanged = defaults.Build(deps);
			for (const auto request : {a, b, c, b, a})
			{
				for (const auto *context : {&original, &unchanged})
				{
					const auto identity = slot.Get(*context).Resolve(request);
					CheckReplay(identity, request);
					Check(identity.mOverrides.empty(), "Identity returned overrides");
				}
				CheckTable(slot.Get(first).Resolve(request), request);
			}
			retained = slot.Get(second).Resolve(c);
		}
		Check(destroyed == 1, "Second provider did not expire with context");
	}
	Check(destroyed == 2, "First provider did not expire with context");
	CheckTable(retained, c);
}
