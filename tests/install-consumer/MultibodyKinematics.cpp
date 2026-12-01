#include <HibikiPhysics/MultibodyKinematics.h>

using namespace HibikiPhysics;

namespace
{
class RecordingProvider final : public MultibodyKinematicsProvider
{
  public:
	explicit RecordingProvider(const MultibodyKinematicsProvider &inCpu) : mCpu(inCpu) {}

	std::unique_ptr<const CompiledMultibody> Build(const MultibodyDescription &inDescription) const override
	{
		++mCalls;
		auto description = inDescription;
		description.mRootReferencePose = Transform({2, 0, 0}, {});
		return mCpu.Build(description);
	}

	mutable int mCalls = 0;

  private:
	const MultibodyKinematicsProvider &mCpu;
};
} // namespace

int main()
{
	std::unique_ptr<const CompiledMultibody> compiled;
	{
		CapabilityConfig defaults;
		defaults.Add(CpuMultibodyKinematicsPlugin());
		auto			  plugin = MakePlugin([&](const MultibodyKinematicsProvider &provider)
											  { compiled = provider.Build({}); }, MultibodyKinematicsSlot());
		const auto		  first = defaults.Mount(plugin);
		auto			 &cpu = MultibodyKinematicsSlot().Get(*first);
		RecordingProvider recording(cpu);
		auto			  config = defaults;
		config.Replace(MultibodyKinematicsSlot().Borrow("external.recording", recording));
		const auto original = defaults.Mount(plugin);
		const auto defaultSelection = original->GetSelections();
		if (defaultSelection.size() != 1 || defaultSelection[0].mImplementation != "hibiki.cpu_multibody_kinematics" ||
			defaultSelection[0].mSlot != "multibody.kinematics" || defaultSelection[0].mReplaced ||
			&MultibodyKinematicsSlot().Get(*original) == &cpu || compiled->Evaluate(compiled->MakeDefaultState()).mLinkPoses[0].GetPosition().mX != 0)
			return 1;
		const auto replaced = config.Mount(plugin);
		const auto selection = replaced->GetSelections();
		if (selection.size() != 1 || selection[0].mSlot != "multibody.kinematics" || selection[0].mImplementation != "external.recording" ||
			!selection[0].mReplaced || recording.mCalls != 1)
			return 2;
	}
	return compiled->Evaluate(compiled->MakeDefaultState()).mLinkPoses[0].GetPosition().mX == 2 ? 0 : 3;
}
