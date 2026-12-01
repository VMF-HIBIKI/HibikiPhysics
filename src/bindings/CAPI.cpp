#include <HibikiPhysics/CAPI.h>
#include <HibikiPhysics/BuildInfo.h>
#include <HibikiPhysics/FreeRigidStep.h>
#include <HibikiPhysics/Scene.h>
#include "BridgeSource.h"
#include <algorithm>
#include <cstdio>
#include <limits>
#include <utility>

using namespace HibikiPhysics;
using Selections = std::vector<PluginContext::Selection>;
using Reports = std::vector<AdvanceReport>;

struct HP_Scene
{
	SceneRuntime runtime;
};
struct HP_Rigid
{
	RigidBodyProperties properties;
	RigidBodyState		state;
};
struct HP_Result
{
	std::variant<Reports, Selections, WorldState, InputResult, RigidBodyState, RigidStepDiagnostics> data;
};

namespace
{
static_assert(sizeof(size_t) == 8 && sizeof(void *) == 8);
static_assert(sizeof(HP_Text) == 24 && alignof(HP_Text) == 8 && offsetof(HP_Text, length) == 16);
static_assert(sizeof(HP_World) == 32 && alignof(HP_World) == 8 && offsetof(HP_World, velocity_scale) == 24);
static_assert(sizeof(HP_Config) == 72 && alignof(HP_Config) == 8 && offsetof(HP_Config, workers) == 64);
static_assert(sizeof(HP_Request) == 24 && alignof(HP_Request) == 8 && offsetof(HP_Request, value) == 16);
static_assert(sizeof(HP_State) == 32 && alignof(HP_State) == 8 && offsetof(HP_State, point_count) == 24);
static_assert(sizeof(HP_Selection) == 56 && alignof(HP_Selection) == 8 && offsetof(HP_Selection, implementation) == 32);
static_assert(sizeof(HP_Diagnostic) == 104 && alignof(HP_Diagnostic) == 8 && offsetof(HP_Diagnostic, message) == 80);
static_assert(sizeof(HP_Report) == 176 && alignof(HP_Report) == 8 && offsetof(HP_Report, error) == 72);
static_assert(sizeof(HP_Input) == 120 && alignof(HP_Input) == 8 && offsetof(HP_Input, error) == 16);
static_assert(sizeof(HP_Properties) == 112 && alignof(HP_Properties) == 8 && offsetof(HP_Properties, inertia) == 40);
static_assert(sizeof(HP_Kinematics) == 112 && alignof(HP_Kinematics) == 8 &&
			  offsetof(HP_Kinematics, angular_velocity_world) == 88);
static_assert(sizeof(HP_RigidState) == 144 && alignof(HP_RigidState) == 8 &&
			  offsetof(HP_RigidState, angular_velocity_body) == 120);
static_assert(sizeof(HP_Loads) == 80 && alignof(HP_Loads) == 8 && offsetof(HP_Loads, torque) == 56);
static_assert(sizeof(HP_Solver) == 88 && alignof(HP_Solver) == 8 && offsetof(HP_Solver, record_trace) == 80);
static_assert(sizeof(HP_Iteration) == 72 && alignof(HP_Iteration) == 8 && offsetof(HP_Iteration, backtracks) == 64);
static_assert(sizeof(HP_RigidDiagnostics) == 192 && alignof(HP_RigidDiagnostics) == 8 &&
			  offsetof(HP_RigidDiagnostics, trace_count) == 184);
static_assert(sizeof(HP_Build) == 136 && alignof(HP_Build) == 8 && offsetof(HP_Build, asan) == 132);
static_assert(std::is_nothrow_move_assignable_v<AdvanceReport> && std::is_nothrow_move_assignable_v<RigidBodyState>);
static_assert(std::is_nothrow_move_assignable_v<decltype(HP_Result::data)>);
thread_local char error[2048]{};
uint32_t		  Fail(uint32_t code, const char *message) noexcept
{
	const int count = std::snprintf(error, sizeof(error), "%s", message);
	if (count < 0 || static_cast<size_t>(count) >= sizeof(error))
	{
		constexpr char suffix[] = " [truncated]";
		auto		  *end = std::end(error) - sizeof(suffix);
		while (end > error && (static_cast<unsigned char>(*end) & 0xc0u) == 0x80u)
			--end;
		std::copy(std::begin(suffix), std::end(suffix), end);
	}
	return code;
}
template <class Fn>
uint32_t Guard(Fn fn) noexcept
{
	try
	{
		error[0] = '\0';
		fn();
		return HP_Error_Ok;
	}
	catch (const std::bad_alloc &e)
	{
		return Fail(HP_Error_OutOfMemory, e.what());
	}
	catch (const std::out_of_range &e)
	{
		return Fail(HP_Error_OutOfRange, e.what());
	}
	catch (const std::invalid_argument &e)
	{
		return Fail(HP_Error_InvalidArgument, e.what());
	}
	catch (const std::length_error &e)
	{
		return Fail(HP_Error_InvalidArgument, e.what());
	}
	catch (const std::exception &e)
	{
		return Fail(HP_Error_Internal, e.what());
	}
	catch (...)
	{
		return Fail(HP_Error_Internal, "unknown native exception");
	}
}
template <class T>
T &Ref(T *ptr)
{
	if (!ptr)
		throw std::invalid_argument("null ABI pointer");
	return *ptr;
}
template <class T>
T &Check(T *p)
{
	if (Ref(p).struct_size < sizeof(T))
		throw std::invalid_argument("short ABI structure");
	return *p;
}
template <class T>
std::span<const T> Array(const T *p, uint64_t n)
{
	if ((!p && n) || n > static_cast<uint64_t>(PTRDIFF_MAX) / sizeof(T))
		throw std::invalid_argument("invalid array pointer or count");
	return {p, static_cast<size_t>(n)};
}
HP_Text Text(std::string_view text) noexcept
{
	return {sizeof(HP_Text), text.data(), text.size()};
}
std::string String(const HP_Text &s)
{
	Check(&s);
	const auto data = Array(s.data, s.length);
	return {data.begin(), data.end()};
}
Vec3 Vec(const HP_Vec3 &v) noexcept
{
	return {v[0], v[1], v[2]};
}
void Copy(Vec3 v, HP_Vec3 &out) noexcept
{
	out[0] = v.mX;
	out[1] = v.mY;
	out[2] = v.mZ;
}
std::vector<Vec3> Points(const HP_Vec3 *p, uint64_t n)
{
	std::vector<Vec3> out;
	const auto		  points = Array(p, n);
	out.reserve(n);
	for (const auto &v : points)
		out.push_back(Vec(v));
	return out;
}
AdvanceRequest Request(const HP_Request *p)
{
	switch (Check(p).kind)
	{
	case HP_Kind_StepBy:
		return StepBy{p->value};
	case HP_Kind_AdvanceTo:
		return AdvanceTo{p->value};
	default:
		throw std::invalid_argument("unknown request kind");
	}
}
template <class Fn>
uint32_t Produce(HP_Result **out, Fn fn)
{
	return Guard(
		[&]
		{
			Ref(out) = nullptr;
			auto value = std::make_unique<HP_Result>();
			fn(*value);
			*out = value.release();
		});
}
template <class T>
const T &Get(HP_Result *r)
{
	auto *v = std::get_if<T>(&Ref(r).data);
	if (!v)
		throw std::invalid_argument("wrong result kind");
	return *v;
}
template <class T>
const T &One(HP_Result *r, uint64_t i)
{
	if (i)
		throw std::out_of_range("result index");
	return Get<T>(r);
}
HP_Diagnostic Diagnostic(const std::optional<RuntimeDiagnostic> &e) noexcept
{
	if (!e)
		return {};
	return {sizeof(HP_Diagnostic), e->mWorld, e->mBoundaryTime, e->mAcceptedSteps,
			Text(e->mSource), Text(e->mCode), Text(e->mMessage)};
}
void SetOptional(uint32_t &present, unsigned bit, double &destination, std::optional<double> value) noexcept
{
	if (value)
	{
		present |= 1u << bit;
		destination = *value;
	}
}
uint32_t Code(AdvanceStatus value)
{
	switch (value)
	{
	case AdvanceStatus::Accepted:
		return HP_Status_Accepted;
	case AdvanceStatus::AlreadyAtTarget:
		return HP_Status_AlreadyAtTarget;
	case AdvanceStatus::Rejected:
		return HP_Status_Rejected;
	}
	throw std::logic_error("unknown native AdvanceStatus");
}
uint32_t Code(AdvanceReason value)
{
	switch (value)
	{
	case AdvanceReason::None:
		return HP_Reason_None;
	case AdvanceReason::TargetInPast:
		return HP_Reason_TargetInPast;
	case AdvanceReason::TimeOverflow:
		return HP_Reason_TimeOverflow;
	case AdvanceReason::TimeNotAdvanced:
		return HP_Reason_TimeNotAdvanced;
	case AdvanceReason::StateNotFinite:
		return HP_Reason_StateNotFinite;
	case AdvanceReason::StepCountOverflow:
		return HP_Reason_StepCountOverflow;
	}
	throw std::logic_error("unknown native AdvanceReason");
}
uint32_t Code(RigidStepStatus value)
{
	switch (value)
	{
	case RigidStepStatus::Converged:
		return HP_RigidStatus_Converged;
	case RigidStepStatus::IterationLimit:
		return HP_RigidStatus_IterationLimit;
	case RigidStepStatus::Stagnation:
		return HP_RigidStatus_Stagnation;
	case RigidStepStatus::LineSearchFailed:
		return HP_RigidStatus_LineSearchFailed;
	case RigidStepStatus::FactorizationFailed:
		return HP_RigidStatus_FactorizationFailed;
	case RigidStepStatus::NonMinimumStationary:
		return HP_RigidStatus_NonMinimumStationary;
	case RigidStepStatus::RotationIncrementLimit:
		return HP_RigidStatus_RotationIncrementLimit;
	case RigidStepStatus::NumericalFailure:
		return HP_RigidStatus_NumericalFailure;
	}
	throw std::logic_error("unknown native RigidStepStatus");
}
uint32_t Code(RigidFailureStage value)
{
	switch (value)
	{
	case RigidFailureStage::Prepare:
		return HP_Stage_Prepare;
	case RigidFailureStage::Evaluate:
		return HP_Stage_Evaluate;
	case RigidFailureStage::Direction:
		return HP_Stage_Direction;
	case RigidFailureStage::Search:
		return HP_Stage_Search;
	case RigidFailureStage::Reconstruct:
		return HP_Stage_Reconstruct;
	}
	throw std::logic_error("unknown native RigidFailureStage");
}
uint32_t Code(RigidProposalStatus value)
{
	switch (value)
	{
	case RigidProposalStatus::Accepted:
		return HP_Proposal_Accepted;
	case RigidProposalStatus::Unchanged:
		return HP_Proposal_Unchanged;
	case RigidProposalStatus::NonFinite:
		return HP_Proposal_NonFinite;
	case RigidProposalStatus::RotationIncrementLimit:
		return HP_Proposal_RotationIncrementLimit;
	case RigidProposalStatus::ArmijoRejected:
		return HP_Proposal_ArmijoRejected;
	}
	throw std::logic_error("unknown native RigidProposalStatus");
}
} // namespace
uint32_t hibiki_v1_abi_version(void)
{
	return 0x10000;
}
uint32_t hibiki_v1_last_error(HP_Text *out)
{
	if (!out || out->struct_size < sizeof(*out))
		return HP_Error_InvalidArgument;
	*out = Text(error);
	return HP_Error_Ok;
}
uint32_t hibiki_v1_build_info(HP_Build *out)
{
	return Guard(
		[&]
		{
			auto &v = Check(out);
			v = {sizeof(v),
				 Text(GetVersion()),
				 Text(HP_COMPILER),
				 Text(HP_BUILD_TYPE),
				 Text(HP_REVISION),
				 Text(HP_DIRTY),
				 AreInternalAssertionsEnabled(),
				 HP_ASAN};
		});
}
uint32_t hibiki_v1_scene_compile(const HP_Config *config, HP_Scene **out)
{
	return Guard(
		[&]
		{
			Ref(out) = nullptr;
			const auto &c = Check(config);
			SceneConfig scene;
			scene.mCapabilities = {};
			if (!c.workers)
				throw std::invalid_argument("workers must be positive");
			switch (c.scheduler)
			{
			case HP_Scheduler_Sequential:
				if (c.workers != 1)
					throw std::invalid_argument("sequential requires one worker");
				scene.mCapabilities.Add(SequentialBatchSchedulerPlugin());
				break;
			case HP_Scheduler_Static:
				scene.mCapabilities.Add(StaticBatchSchedulerPlugin(c.workers));
				break;
			case HP_Scheduler_WorkStealing:
				scene.mCapabilities.Add(WorkStealingBatchSchedulerPlugin({c.workers}));
				break;
			default:
				throw std::invalid_argument("unknown scheduler");
			}
			scene.mCapabilities.Add(ReferenceStepFlowPlugin());
			scene.mModel.mReferenceVelocities = Points(c.velocities, c.point_count);
			scene.mWorlds.clear();
			for (const auto &w : Array(c.worlds, c.world_count))
			{
				Check(&w);
				scene.mWorlds.push_back({{w.velocity_scale}, Points(w.positions, w.count)});
			}
			RuntimeConfig runtime;
			for (const auto &s : Array(c.inputs, c.input_count))
				runtime.mEnabledInputs.push_back(String(s));
			*out = new HP_Scene{CompileRuntimeScene(scene, runtime)};
		});
}
uint32_t hibiki_v1_scene_world_count(HP_Scene *scene, uint64_t *out)
{
	return Guard([&]
				 { Ref(out) = Ref(scene).runtime.GetWorldCount(); });
}
uint32_t hibiki_v1_rigid_create(const HP_Properties *properties, const HP_Kinematics *initial, HP_Rigid **out)
{
	return Guard(
		[&]
		{
			Ref(out) = nullptr;
			const auto &p = Check(properties);
			const auto &s = Check(initial);
			*out = new HP_Rigid{RigidBodyProperties(p.mass, Vec(p.local_com), Mat3{std::to_array(p.inertia)}),
								RigidBodyState::FromWorldKinematics(
									Transform(Vec(s.position), Quat::FromXYZW(std::to_array(s.orientation))),
									Vec(s.linear_velocity), Vec(s.angular_velocity_world))};
		});
}
uint32_t hibiki_v1_rigid_step(HP_Rigid *body, double dt, const HP_Loads *loads, const HP_Solver *solver,
							  HP_Result **out)
{
	return Produce(out,
				   [&](HP_Result &r)
				   {
					   auto		  &b = Ref(body);
					   const auto &s = Check(solver);
					   const auto &l = Check(loads);
					   if (s.record_trace > 1)
						   throw std::invalid_argument("invalid record_trace flag");
					   auto step = SolveFreeRigidStep(
						   b.properties, b.state, {Vec(l.gravity), Vec(l.force), Vec(l.torque)}, dt,
						   {s.gradient_tolerance, s.max_iterations, s.armijo, s.shrink, s.max_backtracks, s.min_alpha,
							s.initial_relative_damping, s.damping_growth, s.max_damping_retries, s.record_trace != 0});
					   r.data = std::move(step.mDiagnostics);
					   if (step.mNextState)
						   b.state = *step.mNextState;
				   });
}
uint32_t hibiki_v1_result_count(HP_Result *r, uint64_t *out)
{
	return Guard(
		[&]
		{
			Ref(out) = std::visit(
				[](const auto &v) -> uint64_t
				{
					if constexpr (requires { v.size(); })
						return v.size();
					else
						return 1;
				},
				Ref(r).data);
		});
}
uint32_t hibiki_v1_scene_destroy(HP_Scene **handle)
{
	return Guard([&]
				 { delete std::exchange(Ref(handle), nullptr); });
}
uint32_t hibiki_v1_rigid_destroy(HP_Rigid **handle)
{
	return Guard([&]
				 { delete std::exchange(Ref(handle), nullptr); });
}
uint32_t hibiki_v1_result_destroy(HP_Result **handle)
{
	return Guard([&]
				 { delete std::exchange(Ref(handle), nullptr); });
}
uint32_t hibiki_v1_scene_read_state(HP_Scene *scene, uint64_t world, HP_Result **out)
{
	return Produce(out, [&](HP_Result &r)
				   { r.data = Ref(scene).runtime.ReadState(world); });
}
uint32_t hibiki_v1_scene_selections(HP_Scene *scene, HP_Result **out)
{
	return Produce(out,
				   [&](HP_Result &r)
				   {
					   const auto selections = Ref(scene).runtime.GetSelections();
					   r.data.emplace<Selections>(selections.begin(), selections.end());
				   });
}
uint32_t hibiki_v1_scene_advance(HP_Scene *scene, uint64_t world, const HP_Request *request, HP_Result **out)
{
	return Produce(out,
				   [&](HP_Result &r)
				   {
					   auto &reports = r.data.emplace<Reports>(1);
					   reports.front() = Ref(scene).runtime.AdvanceWithReport(world, Request(request));
				   });
}
uint32_t hibiki_v1_scene_advance_all(HP_Scene *scene, const HP_Request *request, HP_Result **out)
{
	return Produce(out, [&](HP_Result &r)
				   { r.data = Ref(scene).runtime.AdvanceAllWithReport(Request(request)); });
}
uint32_t hibiki_v1_scene_advance_batch(HP_Scene *scene, const uint64_t *indices, uint64_t count,
									   const HP_Request *request, HP_Result **out)
{
	return Produce(out,
				   [&](HP_Result &r)
				   {
					   const auto					 selected = Array(indices, count);
					   const std::vector<WorldIndex> worlds(selected.begin(), selected.end());
					   r.data = Ref(scene).runtime.AdvanceBatchWithReport(worlds, Request(request));
				   });
}
uint32_t hibiki_v1_scene_submit_input(HP_Scene *scene, uint64_t world, const HP_Text *channel, double value,
									  HP_Result **out)
{
	return Produce(out, [&](HP_Result &r)
				   { r.data = Ref(scene).runtime.SubmitInput(world, String(Check(channel)), value); });
}
uint32_t hibiki_v1_rigid_read_state(HP_Rigid *body, HP_Result **out)
{
	return Produce(out, [&](HP_Result &r)
				   { r.data = Ref(body).state; });
}
uint32_t hibiki_v1_result_selection_at(HP_Result *result, uint64_t index, HP_Selection *out)
{
	return Guard(
		[&]
		{
			auto	   &dst = Check(out);
			const auto &s = Get<Selections>(result).at(index);
			dst = {sizeof(dst), Text(s.mSlot), Text(s.mImplementation)};
		});
}
uint32_t hibiki_v1_result_input_at(HP_Result *result, uint64_t index, HP_Input *out)
{
	return Guard(
		[&]
		{
			auto	   &dst = Check(out);
			const auto &v = One<InputResult>(result, index);
			dst = {sizeof(dst), v.mError.has_value(), Diagnostic(v.mError)};
		});
}
uint32_t hibiki_v1_result_state_at(HP_Result *result, uint64_t index, HP_State *out)
{
	return Guard(
		[&]
		{
			auto	   &dst = Check(out);
			const auto &v = One<WorldState>(result, index);
			dst = {sizeof(dst), v.mTime, v.mAcceptedSteps, v.mPositions.size()};
		});
}
uint32_t hibiki_v1_result_position_at(HP_Result *result, uint64_t index, HP_Vec3 *out)
{
	return Guard([&]
				 { Copy(Get<WorldState>(result).mPositions.at(index), Ref(out)); });
}
uint32_t hibiki_v1_result_report_at(HP_Result *result, uint64_t index, HP_Report *out)
{
	return Guard(
		[&]
		{
			auto	   &dst = Check(out);
			const auto &v = Get<Reports>(result).at(index);
			const auto &a = v.mAdvance;
			auto		step = std::get_if<StepBy>(&a.mRequest);
			dst = {sizeof(dst),
				   a.mWorld,
				   {sizeof(HP_Request), static_cast<uint32_t>(step ? HP_Kind_StepBy : HP_Kind_AdvanceTo),
					step ? step->mDuration : std::get<AdvanceTo>(a.mRequest).mTime},
				   a.mCommittedTime,
				   a.mAcceptedSteps,
				   Code(a.mStatus),
				   Code(a.mReason),
				   v.mError.has_value(),
				   Diagnostic(v.mError)};
		});
}
uint32_t hibiki_v1_result_rigid_state_at(HP_Result *result, uint64_t index, HP_RigidState *out)
{
	return Guard(
		[&]
		{
			auto	   &dst = Check(out);
			const auto &v = One<RigidBodyState>(result, index);
			dst.kinematics.struct_size = sizeof(HP_Kinematics);
			const auto pose = v.GetComPose();
			Copy(pose.GetPosition(), dst.kinematics.position);
			std::ranges::copy(pose.GetRotation().ToXYZW(), dst.kinematics.orientation);
			Copy(v.GetLinearVelocityWorld(), dst.kinematics.linear_velocity);
			Copy(v.GetAngularVelocityWorld(), dst.kinematics.angular_velocity_world);
			Copy(v.GetAngularVelocityBody(), dst.angular_velocity_body);
		});
}
uint32_t hibiki_v1_result_iteration_at(HP_Result *result, uint64_t index, HP_Iteration *out)
{
	return Guard(
		[&]
		{
			auto	   &dst = Check(out);
			const auto &v = Get<RigidStepDiagnostics>(result).mTrace.at(index);
			dst = {sizeof(dst), v.mEnergyBefore, v.mEnergyAfter, v.mEnergyChange, v.mSlope,
				   v.mAlpha, v.mGradientInfinityNorm, v.mRelativeDamping, v.mBacktracks};
		});
}
uint32_t hibiki_v1_result_diagnostics_at(HP_Result *result, uint64_t index, HP_RigidDiagnostics *out)
{
	return Guard(
		[&]
		{
			auto	   &dst = Check(out);
			const auto &v = One<RigidStepDiagnostics>(result, index);
			dst = {sizeof(dst)};
			dst.status = Code(v.mStatus);
			dst.failure_stage = v.mFailureStage ? Code(*v.mFailureStage) : HP_Stage_Absent;
			dst.step_size = v.mStepSize;
			dst.iterations = v.mIterations;
			dst.evaluation_count = v.mEvaluationCount;
			dst.damping_retries = v.mDampingRetries;
			dst.backtracks = v.mBacktracks;
			dst.non_finite_trials = v.mNonFiniteTrials;
			SetOptional(dst.present, 0, dst.initial_energy, v.mInitialEnergy);
			SetOptional(dst.present, 1, dst.final_energy, v.mFinalEnergy);
			SetOptional(dst.present, 2, dst.initial_gradient_infinity_norm, v.mInitialGradientInfinityNorm);
			SetOptional(dst.present, 3, dst.final_gradient_infinity_norm, v.mFinalGradientInfinityNorm);
			SetOptional(dst.present, 4, dst.final_translation_residual, v.mFinalTranslationResidual);
			SetOptional(dst.present, 5, dst.final_rotation_residual, v.mFinalRotationResidual);
			SetOptional(dst.present, 6, dst.last_translation_increment_norm, v.mLastTranslationIncrementNorm);
			SetOptional(dst.present, 7, dst.last_rotation_increment_norm, v.mLastRotationIncrementNorm);
			SetOptional(dst.present, 8, dst.last_alpha, v.mLastAlpha);
			SetOptional(dst.present, 9, dst.last_slope, v.mLastSlope);
			SetOptional(dst.present, 10, dst.last_relative_damping, v.mLastRelativeDamping);
			SetOptional(dst.present, 11, dst.max_relative_damping, v.mMaxRelativeDamping);
			SetOptional(dst.present, 12, dst.direction_linear_residual, v.mDirectionLinearResidual);
			dst.last_valid_proposal = v.mLastValidProposal ? Code(*v.mLastValidProposal) : HP_Proposal_Absent;
			dst.last_invalid_proposal = v.mLastInvalidProposal ? Code(*v.mLastInvalidProposal) : HP_Proposal_Absent;
			dst.trace_count = v.mTrace.size();
		});
}
