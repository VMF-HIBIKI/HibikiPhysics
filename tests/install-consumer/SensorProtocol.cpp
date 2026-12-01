#include <HibikiPhysics/SensorProtocol.h>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using namespace HibikiPhysics;
using Code = SensorDiagnosticCode;
using Field = SensorField;
constexpr auto infinity = std::numeric_limits<double>::infinity();
constexpr auto nanValue = std::numeric_limits<double>::quiet_NaN();

void Check(bool condition, const char *message)
{
	if (!condition)
		throw std::logic_error(message);
}

class Fixture final : public SensorProvider
{
  public:
	explicit Fixture(int &destroyed) : mDestroyed(destroyed) {}
	~Fixture() override { ++mDestroyed; }
	int			  mCalls{};
	SensorPayload mNext = ContactForceSample{{0, 1, 2}};

  protected:
	SensorPayload DoSample(const SensorRequest &) override
	{
		++mCalls;
		return mNext;
	}

  private:
	int &mDestroyed;
};

void Diagnostic(const SensorResult &result, const SensorRequest &request, Code code, Field field)
{
	const auto &diagnostic = std::get<SensorDiagnostic>(result.mPayload);
	Check(diagnostic.mCode == code && diagnostic.mField == field, "Unexpected diagnostic");
	Check(result.mSensor.mValue == request.mSensor.mValue && result.mContext.mStep == request.mContext.mStep &&
			  (result.mContext.mTimeSeconds == request.mContext.mTimeSeconds || (std::isnan(result.mContext.mTimeSeconds) && std::isnan(request.mContext.mTimeSeconds))),
		  "Request echo mismatch");
}

void CheckValidation()
{
	int			   destroyed = 0;
	Fixture		   provider(destroyed);
	constexpr auto max = std::numeric_limits<std::uint32_t>::max();
	struct InvalidCase
	{
		std::uint64_t id;
		double		  time;
		DepthSpec	  spec;
		Field		  field;
	};
	for (const auto &entry : std::array{
			 InvalidCase{0, -1, {}, Field::Sensor}, InvalidCase{1, -1, {}, Field::Time},
			 InvalidCase{1, nanValue, {}, Field::Time}, InvalidCase{1, infinity, {}, Field::Time},
			 InvalidCase{1, 0, {}, Field::Width}, InvalidCase{1, 0, {1, 0}, Field::Height},
			 InvalidCase{1, 0, {max, max}, Field::ElementCount}})
	{
		SensorRequest request{SensorId(entry.id), {0, entry.time}, entry.spec};
		Diagnostic(provider.Sample(request), request, Code::InvalidInput, entry.field);
	}
	Check(provider.mCalls == 0, "Invalid request reached provider");
	SensorRequest request{SensorId(2), {}, DepthSpec{1, 1}};
	auto		  invalid = [&](SensorPayload payload, Field field)
	{
		provider.mNext = std::move(payload);
		const auto before = provider.mCalls;
		Diagnostic(provider.Sample(request), request, Code::InvalidOutput, field);
		Check(provider.mCalls == before + 1, "Provider call count");
	};
	invalid(SensorDiagnostic{}, Field::Payload);
	invalid(SensorDiagnostic{Code::NoSample, Field::Width}, Field::Payload);
	invalid(SensorDiagnostic{Code::InvalidInput, Field::Payload}, Field::Payload);
	invalid(SensorDiagnostic{Code::InvalidOutput, Field::Time}, Field::Payload);
	invalid(SensorDiagnostic{Code::InvalidInput, std::bit_cast<Field>(std::uint8_t{255})}, Field::Payload);
	for (const auto diagnostic : {SensorDiagnostic{Code::NoSample, Field::None},
								  SensorDiagnostic{Code::InvalidInput, Field::Sensor},
								  SensorDiagnostic{Code::InvalidOutput, Field::Width}})
	{
		provider.mNext = diagnostic;
		const auto before = provider.mCalls;
		Diagnostic(provider.Sample(request), request, diagnostic.mCode, diagnostic.mField);
		Check(provider.mCalls == before + 1, "Diagnostic provider call count");
	}
	invalid(ImuSample{}, Field::Payload);
	invalid(DepthSample{0, 0, {}}, Field::Width);
	invalid(DepthSample{1, 0, {}}, Field::Height);
	invalid(DepthSample{1, 1, {}}, Field::ElementCount);
	for (float value : {0.f, -1.f, -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()})
		invalid(DepthSample{1, 1, {value}}, Field::Payload);
	request.mSpecification = ImuSpec{};
	invalid(ImuSample{{0, infinity, 0}, {}}, Field::Payload);
	invalid(ImuSample{{}, {0, 0, nanValue}}, Field::Payload);
	provider.mNext = ImuSample{{1, 2, 3}, {4, 5, 6}};
	Check(std::get<ImuSample>(provider.Sample(request).mPayload).mAngularVelocity[2] == 6, "Valid IMU");
	request.mSpecification = ContactForceSpec{};
	invalid(ContactForceSample{{nanValue, 0, 0}}, Field::Payload);
	provider.mNext = ContactForceSample{};
	Check(std::get<ContactForceSample>(provider.Sample(request).mPayload).mForce[0] == 0, "Zero contact force");
}

template <typename Error>
void Rejects(auto operation)
{
	try
	{
		operation();
	}
	catch (const Error &)
	{
		return;
	}
	throw std::logic_error("Missing expected registration error");
}

void CheckRegistration()
{
	const auto	&slot = SensorSlot();
	Dependencies required;
	slot.Declare(required);
	CapabilityConfig defaults;
	Rejects<std::invalid_argument>([&]
								   { defaults.Replace(ReferenceSensorPlugin()); });
	defaults.Add(ReferenceSensorPlugin());
	Rejects<std::invalid_argument>([&]
								   { defaults.Add(ReferenceSensorPlugin()); });
	int destroyed = 0;
	Rejects<std::invalid_argument>([&]
								   { defaults.Replace({"hibiki.sensor", "wrong", destroyed}); });
	auto		baseline = defaults.Build(required);
	const auto &selection = baseline.GetSelections()[0];
	Check(selection.mSlot == "hibiki.sensor" && selection.mImplementation == "hibiki.reference_sensor" && !selection.mReplaced, "Reference selection");
	SensorRequest request{SensorId(7), {3, 1.5}, ImuSpec{}};
	auto		  noSample = [&]
	{ Diagnostic(slot.Get(baseline).Sample(request), request, Code::NoSample, Field::None); };
	noSample();
	request.mSpecification = DepthSpec{1, 1};
	noSample();
	request.mSpecification = ContactForceSpec{};
	noSample();
	int	 created = 0;
	auto trial = defaults;
	trial.Replace(slot.Factory("fixture", [&]
							   { ++created; return std::make_unique<Fixture>(destroyed); }));
	Rejects<std::invalid_argument>([&]
								   { trial.Replace(ReferenceSensorPlugin()); });
	auto unused = trial.Build({});
	Check(created == 0 && unused.GetSelections().empty(), "Undeclared provider constructed");
	auto consumer = MakePlugin([&](SensorProvider &provider)
							   { Check(std::get<ContactForceSample>(provider.Sample(request).mPayload).mForce[2] == 2, "Injected force"); }, slot);
	{
		auto first = trial.Mount(consumer);
		{
			auto second = trial.Mount(consumer);
			Check(&slot.Get(*first) != &slot.Get(*second) && created == 2 && destroyed == 0, "Independent scopes");
		}
		Check(first->GetSelections()[0].mReplaced && destroyed == 1, "First scope lifetime");
		Check(std::get<ContactForceSample>(slot.Get(*first).Sample(request).mPayload).mForce[1] == 1, "Surviving provider");
		noSample();
	}
	Check(destroyed == 2, "Factory disposal");
	auto nullConfig = defaults;
	nullConfig.Replace(slot.Factory("null", []
									{ return std::unique_ptr<SensorProvider>{}; }));
	Rejects<std::runtime_error>([&]
								{ (void)nullConfig.Build(required); });
	request.mSpecification = DepthSpec{2, 1};
	const auto retained = [&]
	{
		Fixture external(destroyed);
		external.mNext = DepthSample{2, 1, {3.f, std::numeric_limits<float>::infinity()}};
		auto borrowed = defaults;
		borrowed.Replace(slot.Borrow("borrowed", external));
		auto result = [&]
		{
			auto scope = borrowed.Build(required);
			Check(&slot.Get(scope) == &external, "Borrow identity");
			return slot.Get(scope).Sample(request);
		}();
		Check(external.mCalls == 1 && destroyed == 2, "Borrow lifetime");
		return result;
	}();
	const auto &pixels = std::get<DepthSample>(retained.mPayload).mDepthMeters;
	Check(destroyed == 3 && pixels.at(0) == 3.f && pixels.at(1) == infinity, "Owned depth data");
}
} // namespace

int main()
{
	try
	{
		CheckValidation();
		CheckRegistration();
	}
	catch (const std::exception &error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
