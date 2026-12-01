#include <HibikiPhysics/FreeRigidScene.h>
#include <gtest/gtest.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>

namespace
{
using namespace HibikiPhysics;
constexpr double	 H = 1. / 64;
constexpr std::array Channels{FreeRigidForceX, FreeRigidForceY, FreeRigidForceZ, FreeRigidTorqueX, FreeRigidTorqueY, FreeRigidTorqueZ};
const RuntimeConfig	 AllInputs{{Channels.begin(), Channels.end()}};

FreeRigidWorldConfig Sphere()
{
	return {{1, {}, Mat3::Identity()}, RigidBodyState::FromWorldKinematics({}, {}, {})};
}

FreeRigidWorldConfig MovingBody(WorldIndex index)
{
	const double k = static_cast<double>(index);
	const auto	 rotation = Quat::FromAxisAngle({1, 2, -3}, 0.19 * k);
	const auto	 axes = ToMat3(rotation);
	const Vec3	 offset{0.2, -0.5, 0.3};
	return {{1 + k, offset, axes * Mat3::Diagonal({1, 1.5, 2}) * axes.Transpose()},
			RigidBodyState::FromWorldKinematics({Vec3{k, -k, 2} + rotation.Rotate(offset), rotation}, {0.2, k, -0.3}, {0.1 * k, -0.2, 0.3}),
			index % 2 == 0 ? Vec3{0, 0, -1} : Vec3{0, -9.81, 0}};
}

std::array<double, 3> Components(Vec3 v)
{
	return {v.mX, v.mY, v.mZ};
}

template <std::size_t N>
testing::AssertionResult SameComponentBits(const std::array<double, N> &actual, const std::array<double, N> &reference)
{
	for (std::size_t i = 0; i < N; ++i)
	{
		const auto bits = std::bit_cast<std::uint64_t>(actual[i]);
		const auto expected = std::bit_cast<std::uint64_t>(reference[i]);
		if (bits != expected)
			return testing::AssertionFailure() << std::format("component {} has bits {:#018x}, expected {:#018x}", i, bits, expected);
	}
	return testing::AssertionSuccess();
}

void ExpectExact(const RigidBodyState &actual, const RigidBodyState &reference)
{
	ASSERT_TRUE(SameComponentBits(Components(actual.GetComPose().GetPosition()), Components(reference.GetComPose().GetPosition())));
	ASSERT_TRUE(SameComponentBits(actual.GetComPose().GetRotation().ToXYZW(), reference.GetComPose().GetRotation().ToXYZW()));
	ASSERT_TRUE(SameComponentBits(Components(actual.GetLinearVelocityWorld()), Components(reference.GetLinearVelocityWorld())));
	ASSERT_TRUE(SameComponentBits(Components(actual.GetAngularVelocityBody()), Components(reference.GetAngularVelocityBody())));
	ASSERT_TRUE(SameComponentBits(Components(actual.GetAngularVelocityWorld()), Components(reference.GetAngularVelocityWorld())));
}

RigidBodyState ReadAtBoundary(const SceneRuntime &scene, WorldIndex index)
{
	const auto state = ReadFreeRigidState(scene, index);
	EXPECT_TRUE(SameComponentBits(Components(scene.ReadState(index).mPositions.at(0)), Components(state.GetComPose().GetPosition())));
	return state;
}

void Submit(SceneRuntime &scene, WorldIndex index, const std::array<double, 6> &loads)
{
	for (std::size_t axis = 0; axis < Channels.size(); ++axis)
		ASSERT_FALSE(scene.SubmitInput(index, Channels[axis], loads[axis]).mError);
}

void ExpectAccepted(const AdvanceReport &report)
{
	ASSERT_FALSE(report.mError) << report.mError->mMessage;
	EXPECT_EQ(report.mAdvance.mStatus, AdvanceStatus::Accepted);
}

TEST(FreeRigidScene, ValidatesWorldsAndInputLayoutAtCompileTime)
{
	EXPECT_THROW((void)CompileFreeRigidScene({}), std::invalid_argument);
	std::array rows{Sphere(), Sphere()};
	rows[1].mGravityWorld.mY = std::numeric_limits<double>::infinity();
	EXPECT_THROW((void)CompileFreeRigidScene(rows), std::invalid_argument);
	rows[1] = Sphere();
	rows[1].mNewton.mShrink = 1;
	EXPECT_THROW((void)CompileFreeRigidScene(rows), std::invalid_argument);
	rows[1] = Sphere();
	EXPECT_THROW((void)CompileFreeRigidScene(rows, {{"missing"}}), std::invalid_argument);
	EXPECT_THROW((void)CompileFreeRigidScene(rows, {{FreeRigidForceX, FreeRigidForceX}}), std::invalid_argument);
}

TEST(FreeRigidScene, OwnsConfigurationAndOperationsAcrossMove)
{
	const auto original = MovingBody(2);
	auto	   pair = [&]
	{
		std::array rows{original};
		auto	   a = CompileFreeRigidScene(rows);
		auto	   b = CompileFreeRigidScene(rows);
		rows[0] = Sphere();
		return std::pair{std::move(a), std::move(b)};
	}();
	auto scene = std::move(pair.first);
	ExpectExact(ReadAtBoundary(scene, 0), original.mInitialState);
	const auto initial = scene.ReadState(0);
	EXPECT_EQ(initial.mTime, 0);
	EXPECT_EQ(initial.mAcceptedSteps, 0u);
	ExpectAccepted(scene.AdvanceWithReport(0, StepBy{H}));
	ExpectExact(ReadAtBoundary(pair.second, 0), original.mInitialState);
	const auto reference = SolveFreeRigidStep(original.mProperties, original.mInitialState, {original.mGravityWorld, {}, {}}, H);
	ASSERT_TRUE(reference.mNextState);
	ExpectExact(ReadAtBoundary(scene, 0), *reference.mNextState);
}

TEST(FreeRigidScene, RoutesSixWorldComponentsAndConsumesAcceptedInputs)
{
	const auto row = MovingBody(1);
	auto	   scene = CompileFreeRigidScene(std::array{row}, AllInputs);
	ASSERT_FALSE(scene.SubmitInput(0, FreeRigidForceX, 99).mError);
	Submit(scene, 0, {2, -3, 4, -0.5, 1, 0.25});
	for (double invalid : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
	{
		const auto rejected = scene.SubmitInput(0, FreeRigidForceX, invalid);
		ASSERT_TRUE(rejected.mError);
		EXPECT_EQ(rejected.mError->mCode, "input.non_finite");
	}
	auto reference = row.mInitialState;
	for (RigidStepLoads loads : {RigidStepLoads{row.mGravityWorld, {2, -3, 4}, {-0.5, 1, 0.25}}, RigidStepLoads{row.mGravityWorld, {}, {}}})
	{
		const auto step = SolveFreeRigidStep(row.mProperties, reference, loads, H, row.mNewton);
		ASSERT_TRUE(step.mNextState);
		reference = *step.mNextState;
		ExpectAccepted(scene.AdvanceWithReport(0, StepBy{H}));
		ExpectExact(ReadAtBoundary(scene, 0), reference);
	}
}

void ExpectRejection(const AdvanceReport &report, WorldIndex world, double time, std::uint64_t steps, std::string_view code, std::string_view stage)
{
	const auto &advance = report.mAdvance;
	EXPECT_EQ(advance.mStatus, AdvanceStatus::Rejected);
	EXPECT_EQ(advance.mReason, AdvanceReason::None);
	EXPECT_EQ(advance.mWorld, world);
	EXPECT_EQ(advance.mCommittedTime, time);
	EXPECT_EQ(advance.mAcceptedSteps, steps);
	ASSERT_TRUE(report.mError);
	const auto &error = *report.mError;
	EXPECT_EQ(error.mWorld, world);
	EXPECT_EQ(error.mBoundaryTime, time);
	EXPECT_EQ(error.mAcceptedSteps, steps);
	EXPECT_EQ(error.mSource, "hibiki.free_rigid_body");
	EXPECT_EQ(error.mCode, code);
	EXPECT_NE(error.mMessage.find(stage), std::string::npos);
}

TEST(FreeRigidScene, IterationLimitRollsBackOneWorldAndAllowsPartialLoadReplacement)
{
	std::array rows{Sphere(), Sphere()};
	rows[1].mNewton.mMaxIterations = 0;
	rows[1].mGravityWorld = {0, -3, 0};
	const RuntimeConfig inputs{{FreeRigidForceX, FreeRigidTorqueZ}};
	auto				scene = CompileFreeRigidScene(rows, inputs);
	auto				single = CompileFreeRigidScene(std::span(rows).last(1), inputs);
	ASSERT_FALSE(single.SubmitInput(0, FreeRigidForceX, 2).mError);
	ASSERT_FALSE(scene.SubmitInput(1, FreeRigidForceX, 2).mError);
	ASSERT_FALSE(scene.SubmitInput(1, FreeRigidTorqueZ, 1).mError);
	const auto disabled = scene.SubmitInput(1, FreeRigidForceY, 7);
	ASSERT_TRUE(disabled.mError);
	EXPECT_EQ(disabled.mError->mCode, "input.disabled");
	const auto reports = scene.AdvanceAllWithReport(StepBy{H});
	ASSERT_EQ(reports.size(), 2u);
	ExpectAccepted(reports[0]);
	EXPECT_EQ(scene.ReadState(0).mAcceptedSteps, 1u);
	ExpectRejection(reports[1], 1, 0, 0, "free_rigid.iteration_limit", "Direction");
	ASSERT_TRUE(reports[1].mError);
	RecordProperty("rejected_attempt", reports[1].mError->mMessage);
	ExpectExact(ReadAtBoundary(scene, 1), rows[1].mInitialState);
	ASSERT_FALSE(scene.SubmitInput(1, FreeRigidTorqueZ, 0).mError);
	ExpectAccepted(scene.AdvanceWithReport(1, StepBy{H}));
	ExpectAccepted(single.AdvanceWithReport(0, StepBy{H}));
	const auto state = ReadAtBoundary(scene, 1);
	ExpectExact(state, ReadAtBoundary(single, 0));
	const Vec3 velocity = H * Vec3{2, -3, 0};
	EXPECT_EQ(Components(state.GetLinearVelocityWorld()), Components(velocity));
	EXPECT_EQ(Components(state.GetComPose().GetPosition()), Components(H * velocity));
}

TEST(FreeRigidScene, FailedLineSearchRetainsTorqueForShorterRetry)
{
	std::array rows{Sphere(), Sphere()};
	auto	  &row = rows[1];
	row.mNewton.mMaxBacktracks = row.mNewton.mMaxDampingRetries = 0;
	const RuntimeConfig inputs{{FreeRigidTorqueZ}};
	auto				scene = CompileFreeRigidScene(rows, inputs);
	auto				single = CompileFreeRigidScene(std::span(rows).last(1), inputs);
	const auto			kernel = SolveFreeRigidStep(row.mProperties, row.mInitialState, {{}, {}, {0, 0, 4.5}}, 1, row.mNewton);
	ASSERT_EQ(kernel.mStatus, RigidStepStatus::LineSearchFailed);
	ASSERT_EQ(kernel.mDiagnostics.mFailureStage, RigidFailureStage::Search);
	ASSERT_FALSE(scene.SubmitInput(1, FreeRigidTorqueZ, 4.5).mError);
	const auto reports = scene.AdvanceAllWithReport(StepBy{1});
	ASSERT_EQ(reports.size(), 2u);
	ExpectAccepted(reports[0]);
	ExpectRejection(reports[1], 1, 0, 0, "free_rigid.line_search_failed", "Search");
	ASSERT_TRUE(reports[1].mError);
	RecordProperty("rejected_attempt", reports[1].mError->mMessage);
	ExpectExact(ReadAtBoundary(scene, 1), row.mInitialState);
	EXPECT_EQ(scene.ReadState(1).mTime, 0);
	EXPECT_EQ(scene.ReadState(1).mAcceptedSteps, 0u);
	ASSERT_FALSE(single.SubmitInput(0, FreeRigidTorqueZ, 4.5).mError);
	auto expected = row.mInitialState;
	for (int step = 1; step <= 2; ++step)
	{
		const auto direct = SolveFreeRigidStep(row.mProperties, expected, {{}, {}, {0, 0, step == 1 ? 4.5 : 0.}}, H, row.mNewton);
		ASSERT_TRUE(direct.mNextState);
		expected = *direct.mNextState;
		ExpectAccepted(scene.AdvanceWithReport(1, StepBy{H}));
		ExpectAccepted(single.AdvanceWithReport(0, StepBy{H}));
		ExpectExact(ReadAtBoundary(scene, 1), ReadAtBoundary(single, 0));
		ExpectExact(ReadAtBoundary(scene, 1), expected);
		EXPECT_EQ(scene.ReadState(1).mTime, step * H);
	}
}

TEST(FreeRigidScene, EmptyRejectedAndPastAdvancesPreservePendingForce)
{
	const auto row = Sphere();
	auto	   scene = CompileFreeRigidScene(std::array{row}, {{FreeRigidForceX}});
	auto	   expected = row.mInitialState;
	ASSERT_FALSE(scene.SubmitInput(0, FreeRigidForceX, 2).mError);
	EXPECT_EQ(scene.AdvanceWithReport(0, AdvanceTo{0}).mAdvance.mStatus, AdvanceStatus::AlreadyAtTarget);
	const auto numerical = scene.AdvanceWithReport(0, StepBy{1e-200});
	ExpectRejection(numerical, 0, 0, 0, "free_rigid.numerical_failure", "Prepare");
	ASSERT_TRUE(numerical.mError);
	RecordProperty("rejected_attempt", numerical.mError->mMessage);
	EXPECT_EQ(scene.ReadState(0).mTime, 0);
	EXPECT_EQ(scene.ReadState(0).mAcceptedSteps, 0u);
	ExpectExact(ReadAtBoundary(scene, 0), expected);
	for (int step = 0; step < 2; ++step)
	{
		if (step == 1)
		{
			ASSERT_FALSE(scene.SubmitInput(0, FreeRigidForceX, 2).mError);
			const auto past = scene.AdvanceWithReport(0, AdvanceTo{0});
			EXPECT_EQ(past.mAdvance.mReason, AdvanceReason::TargetInPast);
			ExpectExact(ReadAtBoundary(scene, 0), expected);
		}
		const auto kernel = SolveFreeRigidStep(row.mProperties, expected, {{}, {2, 0, 0}, {}}, H);
		ASSERT_TRUE(kernel.mNextState);
		expected = *kernel.mNextState;
		ExpectAccepted(scene.AdvanceWithReport(0, StepBy{H}));
		ExpectExact(ReadAtBoundary(scene, 0), expected);
	}
}

template <std::size_t N>
double ComponentError(const std::array<double, N> &a, const std::array<double, N> &b, double sign = 1)
{
	double result = 0;
	for (std::size_t i = 0; i < N; ++i)
	{
		if (!std::isfinite(a[i]) || !std::isfinite(b[i]))
			return std::numeric_limits<double>::infinity();
		result = std::max(result, std::abs(a[i] - sign * b[i]));
	}
	return result;
}

struct Peak
{
	double	   mError = -1;
	WorldIndex mWorld = 0;
	int		   mRound = 0;
};
using Peaks = std::array<Peak, 5>;

void CompareTrajectory(const RigidBodyState &actual, const RigidBodyState &reference, WorldIndex world, int round, Peaks &peaks)
{
	const auto		 q = actual.GetComPose().GetRotation().ToXYZW(), r = reference.GetComPose().GetRotation().ToXYZW();
	const std::array errors{
		ComponentError(Components(actual.GetComPose().GetPosition()), Components(reference.GetComPose().GetPosition())),
		std::min(ComponentError(q, r), ComponentError(q, r, -1)),
		ComponentError(Components(actual.GetLinearVelocityWorld()), Components(reference.GetLinearVelocityWorld())),
		ComponentError(Components(actual.GetAngularVelocityBody()), Components(reference.GetAngularVelocityBody())),
		ComponentError(Components(actual.GetAngularVelocityWorld()), Components(reference.GetAngularVelocityWorld()))};
	for (std::size_t i = 0; i < errors.size(); ++i)
	{
		EXPECT_LE(errors[i], 1e-15);
		if (errors[i] > peaks[i].mError)
			peaks[i] = {errors[i], world, round};
	}
}

std::array<double, 6> ReplayLoads(WorldIndex world, int round)
{
	const double k = 1 + static_cast<double>(world);
	if (world == 0)
		return {k, 0, 0, 0, 0, round % 13 == 0 ? 1. : 0.};
	if (round % 7 == 0)
		return {};
	return {0.125 * k, -0.25, round % 11 == 1 ? 2. : 0., 0.005 * k, -0.03125, 0.0625};
}

void CompareReport(const AdvanceReport &actual, const AdvanceReport &single, WorldIndex world)
{
	EXPECT_EQ(actual.mAdvance.mWorld, world);
	EXPECT_EQ(single.mAdvance.mWorld, 0u);
	EXPECT_EQ(actual.mAdvance.mStatus, single.mAdvance.mStatus);
	EXPECT_EQ(actual.mAdvance.mReason, single.mAdvance.mReason);
	EXPECT_EQ(std::bit_cast<std::uint64_t>(actual.mAdvance.mCommittedTime), std::bit_cast<std::uint64_t>(single.mAdvance.mCommittedTime));
	EXPECT_EQ(actual.mAdvance.mAcceptedSteps, single.mAdvance.mAcceptedSteps);
	ASSERT_EQ(actual.mError.has_value(), single.mError.has_value());
	if (actual.mError)
	{
		EXPECT_EQ(actual.mError->mWorld, world);
		EXPECT_EQ(std::bit_cast<std::uint64_t>(actual.mError->mBoundaryTime), std::bit_cast<std::uint64_t>(single.mError->mBoundaryTime));
		EXPECT_EQ(actual.mError->mAcceptedSteps, single.mError->mAcceptedSteps);
		EXPECT_EQ(actual.mError->mCode, single.mError->mCode);
		EXPECT_EQ(actual.mError->mSource, single.mError->mSource);
		EXPECT_EQ(actual.mError->mMessage, single.mError->mMessage);
	}
}

TEST(FreeRigidScene, ReplaysIsolatedWorldsAgainstSequentialAndWorkStealingBatches)
{
	std::vector rows{Sphere()};
	rows[0].mNewton.mMaxIterations = 0;
	while (rows.size() < 8)
		rows.push_back(MovingBody(rows.size()));
	std::vector<SceneRuntime> singles, batches;
	for (const auto &row : rows)
		singles.push_back(CompileFreeRigidScene(std::span(&row, 1), AllInputs));
	for (std::size_t workers : {0u, 1u, 4u})
	{
		auto capabilities = DefaultSceneCapabilities();
		if (workers != 0)
			capabilities.Replace(WorkStealingBatchSchedulerPlugin({workers}));
		batches.push_back(CompileFreeRigidScene(rows, AllInputs, std::move(capabilities)));
		const auto selections = batches.back().GetSelections();
		const auto has = [&](std::string_view id)
		{ return std::ranges::find(selections, id, &PluginContext::Selection::mImplementation) != selections.end(); };
		EXPECT_TRUE(has("hibiki.free_rigid_flow"));
		EXPECT_TRUE(has(workers == 0 ? "hibiki.sequential_batch" : "hibiki.work_stealing_batch"));
	}

	const std::array<WorldIndex, 8> all{0, 1, 2, 3, 4, 5, 6, 7};
	const std::array<WorldIndex, 2> pair{2, 0};
	std::array<Peaks, 3>			peaks{};
	const std::array				schedulers{"sequential", "pool1", "pool4"};
	int								bitwiseWorldComparisons = 0;
	std::string						ledger;
	for (int round = 0; round < 128; ++round)
	{
		SCOPED_TRACE(std::format("round {}", round));
		const bool						  subset = round % 4 == 2;
		const std::span<const WorldIndex> selection = subset ? std::span<const WorldIndex>(pair) : std::span<const WorldIndex>(all);
		const AdvanceRequest			  request = round == 127 ? AdvanceRequest{AdvanceTo{2}} : AdvanceRequest{StepBy{H}};
		for (const auto world : all)
		{
			const auto loads = ReplayLoads(world, round);
			Submit(singles[world], 0, loads);
			for (auto &scene : batches)
				Submit(scene, world, loads);
		}
		std::array<std::vector<AdvanceReport>, 3> results;
		for (std::size_t i = 0; i < batches.size(); ++i)
			results[i] = subset ? batches[i].AdvanceBatchWithReport(selection, request) : batches[i].AdvanceAllWithReport(request);
		for (const auto &result : results)
			ASSERT_EQ(result.size(), selection.size());
		for (std::size_t pos = 0; pos < selection.size(); ++pos)
		{
			const auto world = selection[pos];
			SCOPED_TRACE(std::format("World {}", world));
			const auto single = singles[world].AdvanceWithReport(0, request);
			for (std::size_t i = 0; i < results.size(); ++i)
			{
				SCOPED_TRACE(schedulers[i]);
				CompareReport(results[i][pos], single, world);
			}
			if (world == 0 && round % 13 == 0)
				ExpectRejection(single, 0, single.mAdvance.mCommittedTime, single.mAdvance.mAcceptedSteps, "free_rigid.iteration_limit", "Direction");
			else
				ExpectAccepted(single);
			const auto &report = results[0][pos];
			ledger += std::format("{} {} {} {} {}\n", round, world, report.mAdvance.mCommittedTime, report.mAdvance.mAcceptedSteps, report.mError ? report.mError->mMessage : "accepted");
		}
		for (const auto world : all)
		{
			SCOPED_TRACE(std::format("World {}", world));
			const auto reference = ReadAtBoundary(singles[world], 0);
			const auto referenceBoundary = singles[world].ReadState(0);
			for (std::size_t i = 0; i < batches.size(); ++i)
			{
				SCOPED_TRACE(schedulers[i]);
				const auto state = ReadFreeRigidState(batches[i], world);
				const auto boundary = batches[i].ReadState(world);
				ASSERT_NO_FATAL_FAILURE(ExpectExact(state, reference));
				ASSERT_TRUE(SameComponentBits(Components(boundary.mPositions.at(0)), Components(referenceBoundary.mPositions.at(0))));
				ASSERT_EQ(std::bit_cast<std::uint64_t>(boundary.mTime), std::bit_cast<std::uint64_t>(referenceBoundary.mTime));
				EXPECT_EQ(boundary.mAcceptedSteps, referenceBoundary.mAcceptedSteps);
				++bitwiseWorldComparisons;
				CompareTrajectory(state, reference, world, round, peaks[i]);
			}
		}
	}
	RecordProperty("bitwise_world_comparisons", bitwiseWorldComparisons);
	const std::array metrics{"com", "quaternion", "v_world", "omega_body", "omega_world"};
	for (std::size_t i = 0; i < peaks.size(); ++i)
		for (std::size_t j = 0; j < metrics.size(); ++j)
		{
			const auto &peak = peaks[i][j];
			RecordProperty(std::format("{}_{}", schedulers[i], metrics[j]), std::format("{} {} {}", peak.mError, peak.mWorld, peak.mRound));
		}
	RecordProperty("boundary_results", ledger);
}
} // namespace
