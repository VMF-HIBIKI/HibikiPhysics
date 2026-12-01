#include <HibikiPhysics/JointActuatorProtocol.h>
#include <limits>
#include <stdexcept>
#include <source_location>

using namespace HibikiPhysics;

namespace
{
void Check(bool condition, std::source_location where = std::source_location::current())
{
	if (!condition)
		throw std::logic_error("Joint actuator check failed at line " + std::to_string(where.line()));
}

void Rejects(auto operation)
{
	try
	{
		operation();
	}
	catch (const std::invalid_argument &)
	{
		return;
	}
	throw std::logic_error("Expected invalid_argument");
}

struct Counts
{
	int created = 0;
	int destroyed = 0;
	int calls = 0;
};

class Probe final : public JointActuatorProvider
{
  public:
	explicit Probe(Counts &counts) : mCounts(counts) { ++mCounts.created; }
	~Probe() override { ++mCounts.destroyed; }

  private:
	JointActuatorResult EvaluateValid(const JointActuatorDescriptor &, const JointActuatorInput &) const noexcept override
	{
		++mCounts.calls;
		return {42, JointActuatorDiagnostic::Ok};
	}
	Counts &mCounts;
};

constexpr JointActuatorInput moving{3, -4, 0.01};
void						 CheckEvaluation(const JointActuatorProvider &provider, const JointActuatorDescriptor &descriptor, JointActuatorInput input, JointActuatorDiagnostic expected)
{
	using enum JointActuatorDiagnostic;
	Check(ValidateJointActuator(descriptor, input) == (expected == Placeholder ? Ok : expected));
	const auto result = provider.Evaluate(descriptor, input);
	Check(result.mEffort == 0 && result.mDiagnostic == expected);
}

void CheckParameters(const JointActuatorProvider &provider)
{
	using enum JointActuatorDiagnostic;
	const double			nan = std::numeric_limits<double>::quiet_NaN();
	const double			inf = std::numeric_limits<double>::infinity();
	JointActuatorDescriptor d;
	for (auto axis : {JointAxisKind::Rotary, JointAxisKind::Linear})
	{
		d = {};
		d.mAxis = axis;
		for (unsigned mask = 0; mask < 16; ++mask)
		{
			auto selected = d;
			if (mask & 1)
				selected.mDrive = JointDriveParameters{-2, -3, 1, 2};
			if (mask & 2)
				selected.mLimit.emplace();
			if (mask & 4)
				selected.mElastic = JointElasticParameters{-1, 2, 3};
			if (mask & 8)
				selected.mDryFriction.emplace();
			CheckEvaluation(provider, selected, moving, Placeholder);
		}
		d.mDryFriction = JointDryFrictionParameters{2, 1};
		CheckEvaluation(provider, d, moving, Placeholder);
	}
	for (double bad : {nan, inf, -inf})
	{
		for (auto drive : {JointDriveParameters{bad, 0, 0, 0}, JointDriveParameters{0, bad, 0, 0}, JointDriveParameters{0, 0, bad, 0}, JointDriveParameters{0, 0, 0, bad}})
			CheckEvaluation(provider, {.mDrive = drive}, moving, InvalidDrive);
		for (auto limit : {JointLimitParameters{bad, 0}, JointLimitParameters{0, bad}})
			CheckEvaluation(provider, {.mLimit = limit}, moving, InvalidLimit);
		for (auto elastic : {JointElasticParameters{bad, 0, 0}, JointElasticParameters{0, bad, 0}, JointElasticParameters{0, 0, bad}})
			CheckEvaluation(provider, {.mElastic = elastic}, moving, InvalidElastic);
		for (auto friction : {JointDryFrictionParameters{bad, 0}, JointDryFrictionParameters{0, bad}})
			CheckEvaluation(provider, {.mDryFriction = friction}, moving, InvalidDryFriction);
		CheckEvaluation(provider, {}, {bad, 0, 1}, InvalidState);
		CheckEvaluation(provider, {}, {0, bad, 1}, InvalidState);
		CheckEvaluation(provider, {}, {0, 0, bad}, InvalidTimeStep);
	}
	// Deliberately supply an unknown axis to exercise the public validation boundary.
	// NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
	d = {static_cast<JointAxisKind>(255), JointDriveParameters{0, 0, -1, 0}, JointLimitParameters{2, 1}, JointElasticParameters{0, -1, 0}, JointDryFrictionParameters{-1, 0}};
	JointActuatorInput input{nan, 0, -1};
	CheckEvaluation(provider, d, input, InvalidAxis);
	d.mAxis = JointAxisKind::Linear;
	CheckEvaluation(provider, d, input, InvalidDrive);
	d.mDrive = JointDriveParameters{0, 0, 0, -1};
	CheckEvaluation(provider, d, input, InvalidDrive);
	d.mDrive.reset();
	CheckEvaluation(provider, d, input, InvalidLimit);
	d.mLimit.reset();
	CheckEvaluation(provider, d, input, InvalidElastic);
	d.mElastic = JointElasticParameters{0, 0, -1};
	CheckEvaluation(provider, d, input, InvalidElastic);
	d.mElastic.reset();
	for (auto friction : {JointDryFrictionParameters{-1, 0}, JointDryFrictionParameters{0, -1}, JointDryFrictionParameters{0, 1}})
	{
		d.mDryFriction = friction;
		CheckEvaluation(provider, d, input, InvalidDryFriction);
	}
	d.mDryFriction.reset();
	CheckEvaluation(provider, d, input, InvalidState);
	input.mPosition = 0;
	CheckEvaluation(provider, d, input, InvalidTimeStep);
	CheckEvaluation(provider, d, {}, InvalidTimeStep);
}
} // namespace

int main()
{
	using enum JointActuatorDiagnostic;
	const auto		&slot = JointActuatorSlot();
	CapabilityConfig defaults;
	int				 mounts = 0;
	auto			 consumer = MakePlugin([&](JointActuatorProvider &)
										   { ++mounts; }, slot);
	Rejects([&]
			{ (void)defaults.Mount(consumer); });
	Check(mounts == 0);
	Rejects([&]
			{ defaults.Replace(NullJointActuatorPlugin()); });
	defaults.Add(NullJointActuatorPlugin());
	Rejects([&]
			{ defaults.Add(NullJointActuatorPlugin()); });
	Rejects([&]
			{ defaults.Replace(CapabilitySlot<int>("hibiki.joint_actuator").Borrow("wrong", mounts)); });
	auto old = defaults.Mount(consumer);
	CheckParameters(slot.Get(*old));
	Counts borrowed;
	Probe  probe(borrowed);
	{
		auto copy = defaults;
		copy.Replace(slot.Borrow("probe", probe));
		auto scope = copy.Mount(consumer);
		auto selections = scope->GetSelections();
		Check(selections.size() == 1 && selections[0].mReplaced && selections[0].mImplementation == "probe");
		auto &provider = slot.Get(*scope);
		auto  result = provider.Evaluate({}, moving);
		Check(result.mEffort == 42 && result.mDiagnostic == Ok);
		CheckEvaluation(provider, {}, {}, InvalidTimeStep);
		Check(borrowed.calls == 1);
		CheckEvaluation(slot.Get(*old), {}, moving, Placeholder);
	}
	Check(borrowed.destroyed == 0);
	auto original = defaults.Mount(consumer);
	CheckEvaluation(slot.Get(*original), {}, moving, Placeholder);
	auto selection = original->GetSelections();
	Check(selection.size() == 1 && !selection[0].mReplaced && selection[0].mImplementation == "hibiki.joint_actuator.null");

	Counts owned;
	auto   copy = defaults;
	copy.Replace(slot.Factory("counted", [&]
							  { return std::make_unique<Probe>(owned); }));
	(void)copy.Build({});
	Check(owned.created == 0);
	auto first = copy.Mount(consumer);
	auto second = copy.Mount(consumer);
	Check(&slot.Get(*first) != &slot.Get(*second));
	first.reset();
	Check(owned.destroyed == 1 && slot.Get(*second).Evaluate({}, moving).mEffort == 42);
	second.reset();
	Check(owned.created == 2 && owned.destroyed == 2);
	auto throwing = MakePlugin([](JointActuatorProvider &)
							   { throw std::invalid_argument("mount failed"); }, slot);
	Rejects([&]
			{ (void)copy.Mount(throwing); });
	Check(owned.created == 3 && owned.destroyed == 3);
}
