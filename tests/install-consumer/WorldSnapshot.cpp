#include <HibikiPhysics/Scene.h>
#include <algorithm>
#include <array>
#include <bit>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

namespace
{
using namespace HibikiPhysics;
using Bytes = std::vector<std::byte>;
using Code = SnapshotErrorCode;
constexpr std::array<WorldIndex, 3> All{0, 1, 2};
constexpr std::array<WorldIndex, 2> Selected{2, 0};
constexpr std::string_view			Scale = "hibiki.reference_motion_scale";

void Check(bool inCondition, const char *inMessage)
{
	if (!inCondition)
		throw std::runtime_error(inMessage);
}

template <class Callback>
SnapshotError Expect(Code inCode, Callback inCall)
{
	try
	{
		inCall();
	}
	catch (const SnapshotError &error)
	{
		if (error.code() != inCode)
			throw std::runtime_error("Unexpected snapshot error: " + std::string(error.what()));
		if (inCode == Code::CodecFailure)
		{
			const auto *nested = dynamic_cast<const std::nested_exception *>(&error);
			Check(nested && nested->nested_ptr(), "Codec failure lost its original exception");
		}
		return error;
	}
	throw std::runtime_error("Expected snapshot error");
}

void AppendWord(Bytes &ioBytes, std::uint64_t inWord)
{
	for (unsigned i = 0; i < 8; ++i)
		ioBytes.push_back(static_cast<std::byte>((inWord >> (8 * i)) & 255));
}

// Counts independently owned history buffers, including transient codec candidates.
struct History
{
	static inline int sLive = 0;
	explicit History(std::uint64_t inSeed) : mTrace{inSeed} { ++sLive; }
	History(const History &inOther) : mTrace(inOther.mTrace) { ++sLive; }
	~History() { --sLive; }
	std::vector<std::uint64_t> mTrace;
};

struct Fixture
{
	int						  mInitializations = 0;
	std::optional<WorldIndex> mBadInit;
	std::optional<WorldIndex> mBadDecode;
	bool					  mBadEncode = false;
	StepOperation			  mHistory;
	StepFlow				  mFlow;
	SceneConfig				  mConfig;
	RuntimeConfig			  mRuntime{{"impulse", std::string(Scale)}};
	SnapshotOptions			  mOptions{{}, {{"hibiki.step_flow", "test.flow", "test.flow.v1", {std::byte{2}}, SnapshotParticipation::OperationState, "history"}}};

	Fixture(std::uint32_t inVersion = 1, double inMaximum = 8.0)
		: mHistory(MakeSnapshotStepOperation<History>(
			  "history", {{"impulse", -1, inMaximum}},
			  [this](WorldIndex index, const CompiledModel &, const CompiledWorldParameters &parameters)
			  {
				  ++mInitializations;
				  if (mBadInit == index)
					  throw std::domain_error("init failure");
				  return History(17 + index + static_cast<std::uint64_t>(parameters.mVelocityScale));
			  },
			  [](const History &history)
			  { return history; },
			  [](History &history, StepContext &context) -> StepOutcome
			  {
				  const auto cursor = history.mTrace.back() * 6364136223846793005ULL + 1;
				  history.mTrace.push_back(cursor);
				  context.Positions()[0].mY += static_cast<double>(cursor >> 48) * context.Duration() * context.Input("impulse").value_or(1);
				  if (context.Input("impulse") == -1.0)
					  return StepFailure{"retry", "Negative impulse"};
				  return {};
			  },
			  {{"test.history.v1", "test.trace", inVersion, {std::byte{17}}},
			   [this](const History &history)
			   {
				   if (mBadEncode)
					   throw std::domain_error("encode failure");
				   Bytes bytes;
				   AppendWord(bytes, history.mTrace.size());
				   for (auto word : history.mTrace)
					   AppendWord(bytes, word);
				   return bytes;
			   },
			   [this](BoundedReader &reader, WorldIndex index, const CompiledModel &, const CompiledWorldParameters &)
			   {
				   const auto count = reader.ReadU64();
				   if (!count || count > reader.Remaining() / 8)
					   throw std::domain_error("invalid history size");
				   History history(reader.ReadU64());
				   for (std::size_t i = 1; i < count; ++i)
					   history.mTrace.push_back(reader.ReadU64());
				   if (mBadDecode == index)
					   throw std::domain_error("decode failure");
				   return history;
			   }})),
		  mFlow{{ReferencePointOperation(), mHistory}, [](StepCalls &calls)
				{ calls.Run(0); calls.Run(1); calls.Run(1); }}
	{
		mConfig.mWorlds.resize(3);
		mConfig.mModel.mReferenceVelocities = {{1.25, -0.5, 3}, {-5, 4.5, 6}};
		for (std::size_t i = 0; i < 3; ++i)
		{
			const double n = static_cast<double>(i + 1);
			mConfig.mWorlds[i] = {{n}, {{-0.0, n, -n}, {n + 3, n * 2, -0.0}}};
		}
		mConfig.mCapabilities.Add(StepFlowSlot().Borrow("test.flow", mFlow));
	}
	SceneRuntime Compile() const { return CompileSnapshotScene(mConfig, mRuntime, mOptions); }
};

void Input(SceneRuntime &ioScene, WorldIndex inWorld, std::string_view inName, double inValue)
{
	Check(!ioScene.SubmitInput(inWorld, inName, inValue).mError, "Input rejected");
}

void Prime(SceneRuntime &ioScene)
{
	for (WorldIndex i = 0; i < ioScene.GetWorldCount(); ++i)
	{
		const double n = static_cast<double>(i + 1);
		Check(ioScene.Advance(i, StepBy{n * 0.125}).mStatus == AdvanceStatus::Accepted, "Prime step");
		Input(ioScene, i, Scale, n);
		Input(ioScene, i, "impulse", n + 1);
	}
}

void Same(const SceneRuntime &inActual, const SceneRuntime &inControl, WorldIndex inWorld)
{
	const auto a = inActual.ReadState(inWorld);
	const auto b = inControl.ReadState(inWorld);
	auto	   bits = [](double value)
	{ return std::bit_cast<std::uint64_t>(value); };
	Check(bits(a.mTime) == bits(b.mTime) && a.mAcceptedSteps == b.mAcceptedSteps && a.mPositions.size() == b.mPositions.size(), "Boundary differs");
	for (std::size_t i = 0; i < a.mPositions.size(); ++i)
	{
		const auto p = a.mPositions[i];
		const auto q = b.mPositions[i];
		Check(bits(p.mX) == bits(q.mX) && bits(p.mY) == bits(q.mY) && bits(p.mZ) == bits(q.mZ), "Position bits differ");
	}
	Check(std::any_cast<History>(inActual.ReadOperationState(inWorld, "history")).mTrace ==
			  std::any_cast<History>(inControl.ReadOperationState(inWorld, "history")).mTrace,
		  "Operation history differs");
}

void AdvanceTogether(SceneRuntime &ioScene, SceneRuntime &ioControl, WorldIndex inWorld, AdvanceRequest inRequest, AdvanceStatus inStatus)
{
	Check(ioScene.Advance(inWorld, inRequest).mStatus == inStatus, "Unexpected step status");
	Check(ioControl.Advance(inWorld, inRequest).mStatus == inStatus, "Unexpected control status");
	Same(ioScene, ioControl, inWorld);
}

void ResetCase()
{
	Fixture fixture;
	auto	scene = fixture.Compile();
	auto	control = fixture.Compile();
	auto	initial = fixture.Compile();
	Prime(scene);
	Prime(control);
	const auto *model = &scene.GetModel(0);
	const auto *parameters = &scene.GetParameters(2);
	fixture.mConfig.mWorlds[2].mInitialPositions[0].mX = 500;
	const int calls = fixture.mInitializations;
	scene.ResetBatch({});
	try
	{
		scene.ResetBatch(std::array<WorldIndex, 2>{2, 2});
		throw std::runtime_error("duplicate accepted");
	}
	catch (const std::invalid_argument &)
	{
	}
	try
	{
		scene.ResetBatch(std::array<WorldIndex, 2>{2, 3});
		throw std::runtime_error("range accepted");
	}
	catch (const std::out_of_range &)
	{
	}
	Check(calls == fixture.mInitializations, "Invalid or empty reset initialized World");
	const auto before = scene.CaptureSnapshotBatch(All);
	fixture.mBadInit = 0;
	try
	{
		scene.ResetBatch(Selected);
		throw std::runtime_error("init failure ignored");
	}
	catch (const std::domain_error &)
	{
	}
	Check(fixture.mInitializations == calls + 2 && scene.CaptureSnapshotBatch(All) == before, "Failed reset published state");
	for (auto index : All)
		AdvanceTogether(scene, control, index, StepBy{0.25}, AdvanceStatus::Accepted);
	fixture.mBadInit.reset();
	Input(scene, 1, Scale, 3.5);
	Input(control, 1, Scale, 3.5);
	for (auto index : Selected)
		Input(scene, index, "impulse", 7);
	scene.ResetBatch(Selected);
	scene.Reset(0);
	Check(fixture.mInitializations == calls + 5 && &scene.GetModel(0) == model && &scene.GetParameters(2) == parameters, "Reset changed compiled storage or init count");
	for (auto index : Selected)
	{
		Same(scene, initial, index);
		AdvanceTogether(scene, initial, index, StepBy{0.125}, AdvanceStatus::Accepted);
	}
	AdvanceTogether(scene, control, 1, StepBy{0.25}, AdvanceStatus::Accepted);
}

void ReplayCase()
{
	Fixture fixture;
	auto	control = fixture.Compile();
	Prime(control);
	const auto bytes = [&]
	{ auto source = fixture.Compile(); Prime(source); return source.CaptureSnapshotBatch(Selected); }();
	auto scene = fixture.Compile();
	auto branch = fixture.Compile();
	branch.RestoreSnapshot(0, bytes);
	const auto independent = branch.CaptureSnapshot(0);
	scene.RestoreSnapshotBatch(std::array<WorldIndex, 2>{0, 2}, bytes);
	for (auto index : Selected)
	{
		Same(scene, control, index);
		AdvanceTogether(scene, control, index, AdvanceTo{scene.ReadState(index).mTime}, AdvanceStatus::AlreadyAtTarget);
		AdvanceTogether(scene, control, index, StepBy{0.125}, AdvanceStatus::Accepted);
		Input(scene, index, "impulse", -1);
		Input(control, index, "impulse", -1);
		AdvanceTogether(scene, control, index, StepBy{0.5}, AdvanceStatus::Rejected);
		Input(scene, index, "impulse", 2);
		Input(control, index, "impulse", 2);
		AdvanceTogether(scene, control, index, AdvanceTo{1.25}, AdvanceStatus::Accepted);
	}
	Check(branch.CaptureSnapshot(0) == independent, "Independent branch changed");
	scene.RestoreSnapshot(0, bytes);
	scene.RestoreSnapshot(0, bytes);
	Same(scene, branch, 0);
	auto observer = fixture.Compile();
	Same(scene, observer, 1);
	const auto empty = scene.CaptureSnapshotBatch({});
	scene.RestoreSnapshotBatch({}, empty);
	Expect(Code::InvalidWorldSet, [&]
		   { scene.RestoreSnapshot(1, empty); });
	Expect(Code::InvalidWorldSet, [&]
		   { scene.RestoreSnapshotBatch(Selected, independent); });
}

void IncompatibleCase()
{
	Fixture source;
	auto	scene = source.Compile();
	Prime(scene);
	const auto bytes = scene.CaptureSnapshotBatch(Selected);
	auto	   mismatch = [&](Fixture &target)
	{
		auto destination = target.Compile();
		Prime(destination);
		auto control = target.Compile();
		Prime(control);
		const auto before = destination.CaptureSnapshotBatch(Selected);
		Expect(Code::ConfigMismatch, [&]
			   { destination.RestoreSnapshot(0, bytes); });
		Check(destination.CaptureSnapshotBatch(Selected) == before, "Incompatible restore modified state");
		for (auto index : All)
			AdvanceTogether(destination, control, index, StepBy{0.25}, AdvanceStatus::Accepted);
	};
	Fixture count;
	count.mConfig.mWorlds.push_back(count.mConfig.mWorlds.front());
	mismatch(count);
	Fixture model;
	model.mConfig.mModel.mReferenceVelocities[0].mY = 7;
	mismatch(model);
	Fixture scale;
	scale.mConfig.mWorlds[1].mParameters.mVelocityScale = 7;
	mismatch(scale);
	Fixture initial;
	initial.mConfig.mWorlds[1].mInitialPositions[0].mX = +0.0;
	mismatch(initial);
	Fixture order;
	std::reverse(order.mFlow.mOperations.begin(), order.mFlow.mOperations.end());
	mismatch(order);
	Fixture schema(2);
	mismatch(schema);
	Fixture bounds(1, 9);
	mismatch(bounds);
	Fixture inputs;
	std::reverse(inputs.mRuntime.mEnabledInputs.begin(), inputs.mRuntime.mEnabledInputs.end());
	mismatch(inputs);
	Fixture program;
	program.mOptions.mParticipants[0].mConfiguration = {std::byte{1}};
	program.mFlow.mExecute = [](StepCalls &calls)
	{ calls.Run(0); calls.Run(1); };
	mismatch(program);
}

void LifetimeCase()
{
	Check(History::sLive == 0, "Initial live buffers");
	{
		Fixture fixture;
		auto	scene = fixture.Compile();
		auto	control = fixture.Compile();
		Prime(scene);
		Prime(control);
		const auto	bytes = scene.CaptureSnapshotBatch(Selected);
		const Bytes original(bytes.begin(), bytes.end());
		const int	live = History::sLive;
		for (int i = 0; i < 16; ++i)
		{
			scene.ResetBatch(Selected);
			auto before = scene.CaptureSnapshotBatch(All);
			fixture.mBadDecode = 0;
			const auto error = Expect(Code::CodecFailure, [&]
									  { scene.RestoreSnapshot(2, bytes); });
			Check(error.world() == 0 && error.operation() == "history", "Missing decoder error context");
			Check(History::sLive == live && before == scene.CaptureSnapshotBatch(All) && original == bytes, "Unselected decoder failure leaked or published");
			fixture.mBadDecode.reset();
			scene.RestoreSnapshotBatch(Selected, bytes);
			Check(History::sLive == live, "Successful restore leaked");
		}
		fixture.mBadEncode = true;
		Expect(Code::CodecFailure, [&]
			   { (void)scene.CaptureSnapshot(0); });
		fixture.mBadEncode = false;
		fixture.mBadDecode = 0;
		Expect(Code::CodecFailure, [&]
			   { scene.RestoreSnapshotBatch(Selected, bytes); });
		for (auto index : All)
			AdvanceTogether(scene, control, index, StepBy{0.25}, AdvanceStatus::Accepted);
	}
	Check(History::sLive == 0, "Final live buffers");
}

void Put(Bytes &ioBytes, std::size_t inOffset, std::uint64_t inValue, unsigned inWidth = 8)
{
	for (unsigned i = 0; i < inWidth; ++i)
		ioBytes.at(inOffset + i) = static_cast<std::byte>((inValue >> (8 * i)) & 255);
}

void Seal(Bytes &ioBytes)
{
	Put(ioBytes, 12, ioBytes.size());
	std::uint32_t crc = ~0U;
	for (auto b : std::span(ioBytes).first(ioBytes.size() - 4))
	{
		crc ^= std::to_integer<unsigned>(b);
		for (unsigned bit = 0; bit < 8; ++bit)
			crc = (crc & 1U) ? (crc >> 1) ^ 0x82f63b78U : crc >> 1;
	}
	Put(ioBytes, ioBytes.size() - 4, ~crc, 4);
}

void CorruptCase()
{
	Fixture fixture;
	auto	source = fixture.Compile();
	Prime(source);
	const auto good = source.CaptureSnapshotBatch(Selected);
	auto	   target = fixture.Compile();
	auto	   control = fixture.Compile();
	Prime(target);
	Prime(control);
	target.AdvanceAll(StepBy{0.5});
	control.AdvanceAll(StepBy{0.5});
	for (auto index : All)
	{
		Input(target, index, "impulse", 5);
		Input(control, index, "impulse", 5);
	}
	const auto before = target.CaptureSnapshotBatch(All);
	auto	   reject = [&](const Bytes &bad, Code code)
	{
		const Bytes original(bad.begin(), bad.end());
		Expect(code, [&]
			   { target.RestoreSnapshotBatch(Selected, bad); });
		Check(bad == original && target.CaptureSnapshotBatch(All) == before, "Failed restore changed archive or live state");
	};

	BoundedReader reader(good);
	reader.ReadBytes(36);
	reader.ReadBytes(reader.ReadU64());
	const auto build = reader.Offset();
	reader.ReadBytes(64);
	const auto manifest = reader.Offset();
	for (unsigned i = 0; i < 4; ++i)
		reader.ReadBytes(reader.ReadU64());
	const auto first = reader.Offset();
	reader.ReadBytes(reader.ReadU64());
	const auto second = reader.Offset();
	reader.ReadU64();
	const auto index = reader.Offset();
	reader.ReadBytes(24);
	const auto points = reader.Offset();
	reader.ReadBytes(reader.ReadU64() * 24);
	reader.ReadU64();
	const auto flag = reader.Offset();
	// Both enabled inputs have pending values in this record.
	reader.ReadBytes(18);
	const auto operations = reader.Offset();
	reader.ReadU64();
	const auto reference = reader.Offset();
	reader.ReadBytes(reader.ReadU64());
	const auto history = reader.Offset();

	const auto maximum = std::numeric_limits<std::uint64_t>::max();
	auto	   field = [&](std::size_t offset, std::uint64_t value, unsigned width, Code code)
	{
		auto bad = good;
		Put(bad, offset, value, width);
		Seal(bad);
		reject(bad, code);
	};
	for (auto cut : {std::size_t{0}, std::size_t{19}, manifest + 4, first + 14, history + 13, good.size() - 1})
		reject(Bytes(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(cut)), Code::Truncated);
	for (auto cut : {manifest + 4, second + 11, history + 13})
	{
		Bytes bad(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(cut));
		bad.resize(cut + 4);
		Seal(bad);
		reject(bad, Code::Truncated);
	}
	auto flip = good;
	flip[index] ^= std::byte{1};
	reject(flip, Code::CorruptArchive);
	auto trailing = good;
	trailing.push_back(std::byte{});
	reject(trailing, Code::CorruptArchive);
	Seal(trailing);
	reject(trailing, Code::CorruptArchive);
	field(0, 0, 1, Code::UnsupportedFormat);
	field(8, 42, 4, Code::UnsupportedFormat);
	field(build, std::to_integer<unsigned>(good[build]) ^ 1U, 1, Code::BuildMismatch);
	field(manifest - 8, 0, 8, Code::CorruptArchive);
	field(28, maximum, 8, Code::InvalidWorldSet);
	field(manifest, maximum, 8, Code::Truncated);
	field(second, maximum, 8, Code::Truncated);
	field(index, 2, 8, Code::InvalidWorldSet);
	field(index, 3, 8, Code::InvalidWorldSet);
	field(index, 1, 8, Code::InvalidWorldSet);
	field(points, maximum, 8, Code::InvalidState);
	field(points + 8, std::bit_cast<std::uint64_t>(std::numeric_limits<double>::infinity()), 8, Code::InvalidState);
	field(index + 8, std::bit_cast<std::uint64_t>(-1.0), 8, Code::InvalidState);
	field(index + 8, 0x7ff8000000000000ULL, 8, Code::InvalidState);
	field(index + 16, 0, 8, Code::InvalidState);
	field(flag, 2, 1, Code::CorruptArchive);
	field(flag + 1, std::bit_cast<std::uint64_t>(9.0), 8, Code::InvalidState);
	field(operations, maximum, 8, Code::InvalidState);
	field(history, maximum, 8, Code::Truncated);
	field(history + 8, maximum, 8, Code::CodecFailure);
	auto nonempty = good;
	nonempty.insert(nonempty.begin() + static_cast<std::ptrdiff_t>(reference + 8), std::byte{42});
	Put(nonempty, reference, 1);
	Put(nonempty, second, good.size() - 4 - second - 8 + 1);
	Seal(nonempty);
	reject(nonempty, Code::CodecFailure);
	Expect(Code::CorruptArchive, [&]
		   { target.RestoreSnapshotBatch({}, flip); });
	for (auto world : All)
		AdvanceTogether(target, control, world, StepBy{0.25}, AdvanceStatus::Accepted);
	auto saturated = good;
	Put(saturated, index + 16, maximum);
	Seal(saturated);
	target.RestoreSnapshot(0, saturated);
	Check(target.Advance(0, StepBy{0.25}).mReason == AdvanceReason::StepCountOverflow, "Maximum steps must restore");
}

struct ImageArchive final : SnapshotArchive
{
	mutable SnapshotImage  mImage{};
	std::vector<std::byte> Pack(const SnapshotImage &inImage) const override
	{
		mImage = inImage;
		return {};
	}
	SnapshotImage Unpack(std::span<const std::byte>, const SnapshotReadLimits &) const override { return mImage; }
};

void ParticipantPreflightCase()
{
	Fixture							fixture;
	const CapabilitySlot<const int> dependency("");
	const int						setting = 2;
	fixture.mConfig.mCapabilities.Add(dependency.Borrow("test.setting", setting));
	fixture.mConfig.mCapabilities.Replace(StepFlowSlot().Factory("test.flow", [&](const int &value)
																 {
		Check(value == setting, "Empty-name dependency was not mounted");
		return std::make_unique<StepFlow>(fixture.mFlow); }, dependency));
	const SnapshotParticipant description{"", "test.setting", "v1", {}, SnapshotParticipation::Stateless, {}};
	fixture.mOptions.mParticipants.push_back(description);
	const auto supported = fixture.Compile();
	const auto initial = supported.CaptureSnapshotBatch(All);
	fixture.mOptions.mParticipants.pop_back();
	for (const bool explicitlyUnsupported : {false, true})
	{
		if (explicitlyUnsupported)
		{
			auto unsupported = description;
			unsupported.mState = SnapshotParticipation::Unsupported;
			fixture.mOptions.mParticipants.push_back(std::move(unsupported));
		}
		auto scene = fixture.Compile();
		auto control = fixture.Compile();
		Prime(scene);
		Prime(control);
		Expect(Code::UnsupportedParticipant, [&]
			   { (void)scene.CaptureSnapshotBatch(Selected); });
		Expect(Code::UnsupportedParticipant, [&]
			   { scene.RestoreSnapshotBatch(Selected, initial); });
		for (auto world : All)
		{
			Same(scene, control, world);
			AdvanceTogether(scene, control, world, StepBy{0.25}, AdvanceStatus::Accepted);
		}
	}
}

void CodecDefaultVersionCase()
{
	auto makeOperation = [](std::optional<std::uint32_t> version)
	{
		OperationCodec<std::uint8_t> codec;
		codec.mIdentity.mImplementation = "test.counter";
		codec.mIdentity.mSchema = "test.byte";
		if (version)
			codec.mIdentity.mVersion = *version;
		codec.mEncode = [](std::uint8_t n)
		{ return Bytes{static_cast<std::byte>(n)}; };
		codec.mDecode = [](BoundedReader &reader, WorldIndex, const CompiledModel &, const CompiledWorldParameters &)
		{ return reader.ReadU8(); };
		return MakeSnapshotStepOperation<std::uint8_t>("counter", {}, [](WorldIndex, const CompiledModel &, const CompiledWorldParameters &)
													   { return 0; }, [](std::uint8_t n)
													   { return n; }, [](std::uint8_t &n, StepContext &) -> StepOutcome
													   { ++n; return {}; }, std::move(codec));
	};
	const auto implicit = makeOperation(std::nullopt);
	const auto explicitV1 = makeOperation(1);
	const auto run = [](StepCalls &calls)
	{ calls.Run(0); };
	const StepFlow sourceFlow{{implicit}, run};
	const StepFlow targetFlow{{explicitV1}, run};
	auto		   compile = [](const StepFlow &flow)
	{
		SceneConfig config;
		config.mCapabilities.Add(StepFlowSlot().Borrow("test.flow", flow));
		return CompileSnapshotScene(config, {}, {{}, {{"hibiki.step_flow", "test.flow", "v1", {}, SnapshotParticipation::OperationState, "counter"}}});
	};
	auto source = compile(sourceFlow);
	auto target = compile(targetFlow);
	source.Advance(0, StepBy{1});
	target.RestoreSnapshot(0, source.CaptureSnapshot(0));
	target.Advance(0, StepBy{1});
	Check(std::any_cast<std::uint8_t>(target.ReadOperationState(0, "counter")) == 2, "Default codec version must resume with explicit version 1");
}

void ExtensionCase()
{
	SceneConfig config;
	auto		legacy = CompileScene(config);
	legacy.Advance(0, StepBy{1});
	legacy.Reset(0);
	Check(legacy.ReadState(0).mTime == 0, "Legacy reset");
	Expect(Code::SnapshotUnavailable, [&]
		   { (void)legacy.CaptureSnapshot(0); });
	Expect(Code::SnapshotUnavailable, [&]
		   { legacy.RestoreSnapshot(0, {}); });

	auto	 old = MakeStepOperation<int>("legacy", {}, [](WorldIndex, const CompiledModel &, const CompiledWorldParameters &)
										  { return 5; }, [](int n)
										  { return n; }, [](int &n, StepContext &) -> StepOutcome
										  { ++n; return {}; });
	StepFlow flow{{old}, [](StepCalls &calls)
				  { calls.Run(0); }};
	config.mCapabilities.Add(StepFlowSlot().Borrow("test.legacy", flow));
	auto runtime = CompileRuntimeScene(config, {});
	runtime.Advance(0, StepBy{1});
	runtime.Reset(0);
	Check(std::any_cast<int>(runtime.ReadOperationState(0, "legacy")) == 5, "Runtime reset");
	auto unsupported = CompileSnapshotScene(config, {});
	Expect(Code::UnsupportedParticipant, [&]
		   { (void)unsupported.CaptureSnapshot(0); });
	SnapshotOptions options{{}, {{"hibiki.step_flow", "test.legacy", "v1", {}, SnapshotParticipation::Stateless, {}}}};
	auto			enabled = CompileSnapshotScene(config, {}, options);
	enabled.Advance(0, StepBy{1});
	enabled.Reset(0);
	Expect(Code::UnsupportedOperation, [&]
		   { (void)enabled.CaptureSnapshotBatch({}); });
	options.mParticipants.push_back(options.mParticipants.front());
	try
	{
		(void)CompileSnapshotScene(config, {}, options);
		throw std::runtime_error("Duplicate description accepted");
	}
	catch (const std::invalid_argument &)
	{
	}

	Fixture		  fixture;
	ImageArchive *archive = nullptr;
	int			  mounts = 0;
	auto		  factory = [&]
	{ ++mounts; auto service = std::make_unique<ImageArchive>(); archive = service.get(); return service; };
	fixture.mOptions.mReplacement = SnapshotSlot().Factory("test.archive", factory);
	auto missing = fixture.Compile();
	Expect(Code::UnsupportedParticipant, [&]
		   { (void)missing.CaptureSnapshot(0); });
	fixture.mOptions.mParticipants.push_back({"hibiki.snapshot", "test.archive", "test.v1", {}, SnapshotParticipation::Stateless, {}});
	auto scene = fixture.Compile();
	Check(mounts == 2 && scene.GetSelections().back().mReplaced, "Replacement must mount once per scene");
	Prime(scene);
	(void)scene.CaptureSnapshotBatch(Selected);
	auto	  &firstArchive = *archive;
	const auto original = firstArchive.mImage;
	scene.ResetBatch(Selected);
	auto control = fixture.Compile();
	Prime(control);
	control.ResetBatch(Selected);
	auto *secondArchive = archive;
	(void)control.CaptureSnapshot(0);
	auto reject = [&](Code code, auto mutate)
	{
		firstArchive.mImage = original;
		mutate(firstArchive.mImage);
		Expect(code, [&]
			   { scene.RestoreSnapshot(2, {}); });
		for (auto index : All)
			Same(scene, control, index);
	};
	reject(Code::BuildMismatch, [](SnapshotImage &image)
		   { image.mManifest.mBuild[0] ^= std::byte{1}; });
	reject(Code::ConfigMismatch, [](SnapshotImage &image)
		   { image.mManifest.mSections[1].clear(); });
	reject(Code::ConfigMismatch, [](SnapshotImage &image)
		   { ++image.mWorldCount; });
	reject(Code::InvalidWorldSet, [](SnapshotImage &image)
		   { image.mRecords.back().mIndex = 2; });
	reject(Code::InvalidState, [](SnapshotImage &image)
		   { image.mRecords.back().mInputs.pop_back(); });
	reject(Code::InvalidState, [](SnapshotImage &image)
		   { image.mRecords.back().mOperations.clear(); });
	reject(Code::InvalidState, [](SnapshotImage &image)
		   { image.mRecords.back().mState.mPositions.clear(); });
	reject(Code::InvalidState, [](SnapshotImage &image)
		   { image.mRecords.back().mInputs.back() = 40; });
	firstArchive.mImage = original;
	scene.RestoreSnapshotBatch(Selected, {});
	Check(secondArchive->mImage.mRecords.size() == 1, "Archive services alias");
	fixture.mOptions.mReplacement = SnapshotSlot().Factory("test.other", factory);
	fixture.mOptions.mParticipants.back().mImplementation = "test.other";
	auto other = fixture.Compile();
	archive->mImage = original;
	Expect(Code::ConfigMismatch, [&]
		   { other.RestoreSnapshot(2, {}); });
}

void Persist(bool inWrite, const std::filesystem::path &inPath)
{
	Fixture fixture;
	auto	control = fixture.Compile();
	Prime(control);
	if (inWrite)
	{
		const auto	  bytes = control.CaptureSnapshotBatch(Selected);
		std::ofstream stream(inPath, std::ios::binary | std::ios::trunc);
		stream.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
		stream.close();
		Check(static_cast<bool>(stream), "Could not write snapshot");
		return;
	}
	std::ifstream stream(inPath, std::ios::binary | std::ios::ate);
	const auto	  length = stream.tellg();
	Check(length > 0, "Missing persisted archive");
	Bytes bytes(static_cast<std::size_t>(length));
	stream.seekg(0);
	stream.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
	Check(static_cast<bool>(stream), "Could not read snapshot");
	auto scene = fixture.Compile();
	scene.RestoreSnapshotBatch(Selected, bytes);
	for (auto index : Selected)
	{
		Same(scene, control, index);
		AdvanceTogether(scene, control, index, StepBy{0.375}, AdvanceStatus::Accepted);
		AdvanceTogether(scene, control, index, AdvanceTo{2}, AdvanceStatus::Accepted);
	}
}
} // namespace

int main(int argc, char **argv)
{
	try
	{
		if (argc < 2)
			return 2;
		const std::string_view name = argv[1];
		if (name == "reset")
			ResetCase();
		else if (name == "replay")
			ReplayCase();
		else if (name == "incompatible")
			IncompatibleCase();
		else if (name == "corrupt")
			CorruptCase();
		else if (name == "extension")
			ExtensionCase();
		else if (name == "participant_preflight")
			ParticipantPreflightCase();
		else if (name == "codec_default_version")
			CodecDefaultVersionCase();
		else if (name == "lifetime")
			LifetimeCase();
		else if (argc == 3 && (name == "write" || name == "read"))
			Persist(name == "write", argv[2]);
		else
			return 2;
		Check(History::sLive == 0, "History buffers survived scene destruction");
		return 0;
	}
	catch (const std::exception &error)
	{
		std::cerr << error.what() << '\n';
		return 1;
	}
}
