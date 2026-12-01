#include <HibikiPhysics/ContinuousCollisionProtocol.h>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using namespace HibikiPhysics;
using Status = TimeOfImpactStatus;

void Check(bool condition, const char *message)
{
	if (!condition)
		throw std::runtime_error(message);
}

template <class Error>
void Expect(auto run)
{
	try
	{
		run();
	}
	catch (const Error &)
	{
		return;
	}
	throw std::runtime_error("Missing expected exception");
}

struct Probe
{
	int				   created{}, destroyed{}, calls{};
	TimeOfImpactQuery  seen{};
	TimeOfImpactResult result{};
	bool			   fail{};
};

struct Provider final : ContinuousCollisionProvider
{
	Probe &probe;
	explicit Provider(Probe &state) : probe(state) { ++probe.created; }
	~Provider() override { ++probe.destroyed; }
	TimeOfImpactResult DoQuery(const TimeOfImpactQuery &query) const override
	{
		++probe.calls;
		probe.seen = query;
		if (probe.fail)
			throw std::overflow_error("provider failed");
		return probe.result;
	}
};

bool Equal(Vec3 a, Vec3 b)
{
	return a.mX == b.mX && a.mY == b.mY && a.mZ == b.mZ;
}

bool Equal(const MotionSweep &a, const MotionSweep &b)
{
	return a.mId == b.mId && Equal(a.mStart.GetPosition(), b.mStart.GetPosition()) &&
		   a.mStart.GetRotation().ToXYZW() == b.mStart.GetRotation().ToXYZW() &&
		   Equal(a.mLinearDisplacement, b.mLinearDisplacement) && Equal(a.mAngularDisplacement, b.mAngularDisplacement);
}

void ExpectMiss(const ContinuousCollisionProvider &provider, const TimeOfImpactQuery &query)
{
	const auto result = provider.Query(query);
	Check(result.mStatus == Status::Miss && result.mTime == query.mEnd, "expected miss at interval end");
}

void CheckValidation(const ContinuousCollisionProvider &provider, Probe &probe, const TimeOfImpactQuery &valid)
{
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const double inf = std::numeric_limits<double>::infinity();
	const int	 calls = probe.calls;
	auto		 reject = [&](const TimeOfImpactQuery &query)
	{ Expect<std::invalid_argument>([&]
									{ (void)provider.Query(query); }); };
	auto query = valid;
	query.mA.mId = query.mB.mId;
	reject(query);
	for (double begin : {-0.1, 0.9, nan, -inf})
	{
		query = valid;
		query.mBegin = begin;
		reject(query);
	}
	for (double end : {1.1, nan, inf})
	{
		query = valid;
		query.mEnd = end;
		reject(query);
	}
	for (auto side : {&TimeOfImpactQuery::mA, &TimeOfImpactQuery::mB})
		for (auto displacement : {&MotionSweep::mLinearDisplacement, &MotionSweep::mAngularDisplacement})
			for (auto component : {&Vec3::mX, &Vec3::mY, &Vec3::mZ})
			{
				query = valid;
				((query.*side).*displacement).*component = inf;
				reject(query);
			}
	Check(probe.calls == calls, "invalid input reached provider");

	for (TimeOfImpactResult result : {TimeOfImpactResult{static_cast<Status>(42), valid.mEnd}, {Status::Hit, inf}, {Status::Hit, nan}, {Status::Hit, 0}, {Status::Hit, 1}, {Status::Miss, valid.mBegin}, {Status::Miss, nan}})
	{
		probe.result = result;
		try
		{
			(void)provider.Query(valid);
		}
		catch (const std::invalid_argument &)
		{
			throw std::runtime_error("Provider output was reported as invalid query input");
		}
		catch (const std::logic_error &)
		{
			continue;
		}
		throw std::runtime_error("Invalid provider output was accepted");
	}
	probe.fail = true;
	Expect<std::overflow_error>([&]
								{ (void)provider.Query(valid); });
}

void Run()
{
	const auto	&slot = ContinuousCollisionSlot();
	Probe		 probe;
	Dependencies request;
	slot.Declare(request);
	CapabilityConfig config;
	Expect<std::invalid_argument>([&]
								  { (void)config.Build(request); });
	Expect<std::invalid_argument>([&]
								  { config.Replace(NoHitContinuousCollisionPlugin()); });
	config.Add(NoHitContinuousCollisionPlugin());
	Expect<std::invalid_argument>([&]
								  { config.Add(NoHitContinuousCollisionPlugin()); });
	const auto			original = config.Build(request);
	auto				experiment = config;
	CapabilitySlot<int> wrong("collision.continuous");
	Expect<std::invalid_argument>([&]
								  { experiment.Replace(wrong.Factory("wrong", []
																	 { return std::make_unique<int>(); })); });
	auto replacement = [&]
	{ return slot.Factory("probe", [&]
						  { return std::make_unique<Provider>(probe); }); };
	experiment.Replace(replacement());
	Expect<std::invalid_argument>([&]
								  { experiment.Replace(replacement()); });
	(void)experiment.Build(Dependencies{});
	Check(probe.created == 0, "unrequested provider created");

	TimeOfImpactQuery query;
	query.mB.mId = 7;
	ExpectMiss(slot.Get(original), query);
	query.mBegin = query.mEnd = 0.5;
	ExpectMiss(slot.Get(original), query);
	query = {{0, {{1, 2, 3}, Quat::FromAxisAngle({0, 1, 0}, 0.4)}, {1, 2, 3}, {4, 5, 6}},
			 {7, {{3, 2, 1}, Quat::FromAxisAngle({1, 0, 0}, 0.8)}, {7, 8, 9}, {10, 11, 12}},
			 0.25,
			 0.75};
	auto plugin = MakePlugin([](ContinuousCollisionProvider &) {}, slot);
	{
		const auto	first = experiment.Mount(plugin);
		const auto &provider = slot.Get(*first);
		{
			const auto second = experiment.Mount(plugin);
			Check(&provider != &slot.Get(*second) && probe.created == 2 && probe.destroyed == 0, "mount isolation");
		}
		Check(probe.destroyed == 1, "inner mount cleanup");
		for (double time : {query.mBegin, 0.5, query.mEnd})
		{
			probe.result = {Status::Hit, time};
			const int  calls = probe.calls;
			const auto result = provider.Query(query);
			Check(probe.calls == calls + 1 && result.mTime == time && result.mStatus == Status::Hit, "hit dispatch");
			Check(Equal(probe.seen.mA, query.mA) && Equal(probe.seen.mB, query.mB) && probe.seen.mBegin == query.mBegin && probe.seen.mEnd == query.mEnd, "query forwarding");
		}
		CheckValidation(provider, probe, query);
		ExpectMiss(slot.Get(original), query);
		ExpectMiss(slot.Get(config.Build(request)), query);
	}
	Check(probe.destroyed == 2, "outer mount cleanup");
	auto failing = MakePlugin([](ContinuousCollisionProvider &)
							  { throw std::runtime_error("mount failed"); }, slot);
	Expect<std::runtime_error>([&]
							   { (void)experiment.Mount(failing); });
	Check(probe.created == 3 && probe.destroyed == 3, "failed mount cleanup");
}
} // namespace

int main()
{
	try
	{
		Run();
	}
	catch (const std::exception &error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
