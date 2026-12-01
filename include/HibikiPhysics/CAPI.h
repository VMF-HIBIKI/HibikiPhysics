#pragma once
#include <stdint.h>
#if defined(_WIN32)
#ifdef HIBIKI_CAPI_EXPORTS
#define HP_API __declspec(dllexport)
#else
#define HP_API __declspec(dllimport)
#endif
#define HP_CALL __cdecl
#else
#define HP_API __attribute__((visibility("default")))
#define HP_CALL
#endif
#ifdef __cplusplus
extern "C"
{
#endif
	/* x64, natural alignment. Initialize struct_size on all input structures and
 * top-level accessor outputs. Arrays use fixed v1 element strides. Handles
 * own their data. Serialize calls and destruction of the same handle.
 * Text views borrow from their result (build info is static, last_error is
 * thread-local until the next call). Lengths count UTF-8 bytes without NUL. */
	typedef struct HP_Scene	 HP_Scene;
	typedef struct HP_Result HP_Result;
	typedef struct HP_Rigid	 HP_Rigid;
	typedef double			 HP_Vec3[3];
	typedef double			 HP_Quat[4];
	typedef double			 HP_Matrix[9];
	enum HP_Error
	{
		HP_Error_Ok = 0,
		HP_Error_InvalidArgument = 1,
		HP_Error_OutOfRange = 2,
		HP_Error_OutOfMemory = 3,
		HP_Error_Internal = 4
	};
	enum HP_Scheduler
	{
		HP_Scheduler_Sequential = 0,
		HP_Scheduler_Static = 1,
		HP_Scheduler_WorkStealing = 2
	};
	enum HP_Kind
	{
		HP_Kind_StepBy = 0,
		HP_Kind_AdvanceTo = 1
	};
	enum HP_Status
	{
		HP_Status_Accepted = 0,
		HP_Status_AlreadyAtTarget = 1,
		HP_Status_Rejected = 2
	};
	enum HP_Reason
	{
		HP_Reason_None = 0,
		HP_Reason_TargetInPast = 1,
		HP_Reason_TimeOverflow = 2,
		HP_Reason_TimeNotAdvanced = 3,
		HP_Reason_StateNotFinite = 4,
		HP_Reason_StepCountOverflow = 5
	};
	enum HP_RigidStatus
	{
		HP_RigidStatus_Converged = 0,
		HP_RigidStatus_IterationLimit = 1,
		HP_RigidStatus_Stagnation = 2,
		HP_RigidStatus_LineSearchFailed = 3,
		HP_RigidStatus_FactorizationFailed = 4,
		HP_RigidStatus_NonMinimumStationary = 5,
		HP_RigidStatus_RotationIncrementLimit = 6,
		HP_RigidStatus_NumericalFailure = 7
	};
	enum HP_Stage
	{
		HP_Stage_Absent = 0,
		HP_Stage_Prepare = 1,
		HP_Stage_Evaluate = 2,
		HP_Stage_Direction = 3,
		HP_Stage_Search = 4,
		HP_Stage_Reconstruct = 5
	};
	enum HP_Proposal
	{
		HP_Proposal_Absent = 0,
		HP_Proposal_Accepted = 1,
		HP_Proposal_Unchanged = 2,
		HP_Proposal_NonFinite = 3,
		HP_Proposal_RotationIncrementLimit = 4,
		HP_Proposal_ArmijoRejected = 5
	};
	typedef struct HP_Text
	{
		uint64_t	struct_size;
		const char *data;
		uint64_t	length;
	} HP_Text;
	typedef struct HP_World
	{
		uint64_t	   struct_size;
		const HP_Vec3 *positions;
		uint64_t	   count;
		double		   velocity_scale;
	} HP_World;
	typedef struct HP_Config
	{
		uint64_t		struct_size;
		const HP_Vec3  *velocities;
		uint64_t		point_count;
		const HP_World *worlds;
		uint64_t		world_count;
		const HP_Text  *inputs;
		uint64_t		input_count;
		uint32_t		scheduler;
		uint64_t		workers;
	} HP_Config;
	typedef struct HP_Request
	{
		uint64_t struct_size;
		uint32_t kind;
		double	 value;
	} HP_Request;
	typedef struct HP_State
	{
		uint64_t struct_size;
		double	 time;
		uint64_t accepted_steps;
		uint64_t point_count;
	} HP_State;
	typedef struct HP_Selection
	{
		uint64_t struct_size;
		HP_Text	 slot;
		HP_Text	 implementation;
	} HP_Selection;
	typedef struct HP_Diagnostic
	{
		uint64_t struct_size;
		uint64_t world;
		double	 boundary_time;
		uint64_t accepted_steps;
		HP_Text	 source;
		HP_Text	 code;
		HP_Text	 message;
	} HP_Diagnostic;
	typedef struct HP_Report
	{
		uint64_t	  struct_size;
		uint64_t	  world;
		HP_Request	  request;
		double		  committed_time;
		uint64_t	  accepted_steps;
		uint32_t	  status;
		uint32_t	  reason;
		uint32_t	  has_error;
		HP_Diagnostic error;
	} HP_Report;
	typedef struct HP_Input
	{
		uint64_t	  struct_size;
		uint32_t	  has_error;
		HP_Diagnostic error;
	} HP_Input;
	typedef struct HP_Properties
	{
		uint64_t  struct_size;
		double	  mass;
		HP_Vec3	  local_com;
		HP_Matrix inertia;
	} HP_Properties;
	typedef struct HP_Kinematics
	{
		uint64_t struct_size;
		HP_Vec3	 position;
		HP_Quat	 orientation;
		HP_Vec3	 linear_velocity;
		HP_Vec3	 angular_velocity_world;
	} HP_Kinematics;
	typedef struct HP_RigidState
	{
		uint64_t	  struct_size;
		HP_Kinematics kinematics;
		HP_Vec3		  angular_velocity_body;
	} HP_RigidState;
	typedef struct HP_Loads
	{
		uint64_t struct_size;
		HP_Vec3	 gravity;
		HP_Vec3	 force;
		HP_Vec3	 torque;
	} HP_Loads;
	typedef struct HP_Solver
	{
		uint64_t struct_size;
		double	 gradient_tolerance;
		uint64_t max_iterations;
		double	 armijo;
		double	 shrink;
		uint64_t max_backtracks;
		double	 min_alpha;
		double	 initial_relative_damping;
		double	 damping_growth;
		uint64_t max_damping_retries;
		uint32_t record_trace;
	} HP_Solver;
	typedef struct HP_Iteration
	{
		uint64_t struct_size;
		double	 energy_before;
		double	 energy_after;
		double	 energy_change;
		double	 slope;
		double	 alpha;
		double	 gradient_infinity_norm;
		double	 relative_damping;
		uint64_t backtracks;
	} HP_Iteration;
	typedef struct HP_RigidDiagnostics
	{
		uint64_t struct_size;
		uint32_t status;
		uint32_t failure_stage;
		double	 step_size;
		uint64_t iterations;
		uint64_t evaluation_count;
		uint64_t damping_retries;
		uint64_t backtracks;
		uint64_t non_finite_trials;
		uint32_t present;
		double	 initial_energy;
		double	 final_energy;
		double	 initial_gradient_infinity_norm;
		double	 final_gradient_infinity_norm;
		double	 final_translation_residual;
		double	 final_rotation_residual;
		double	 last_translation_increment_norm;
		double	 last_rotation_increment_norm;
		double	 last_alpha;
		double	 last_slope;
		double	 last_relative_damping;
		double	 max_relative_damping;
		double	 direction_linear_residual;
		uint32_t last_valid_proposal;
		uint32_t last_invalid_proposal;
		uint64_t trace_count;
	} HP_RigidDiagnostics;
	typedef struct HP_Build
	{
		uint64_t struct_size;
		HP_Text	 version;
		HP_Text	 compiler;
		HP_Text	 build_type;
		HP_Text	 revision;
		HP_Text	 dirty;
		uint32_t assertions;
		uint32_t asan;
	} HP_Build;
	/* Diagnostic present bit i corresponds to optional double i in declaration
 * order. Zero stage/proposal denotes absent. result_count counts top-level
 * items. Positions and iterations index the single state/diagnostic result. */
	HP_API uint32_t HP_CALL hibiki_v1_abi_version(void); /* major << 16 | minor */
	HP_API uint32_t HP_CALL hibiki_v1_build_info(HP_Build *out);
	HP_API uint32_t HP_CALL hibiki_v1_scene_compile(const HP_Config *config, HP_Scene **out);
	HP_API uint32_t HP_CALL hibiki_v1_scene_destroy(HP_Scene **handle);
	HP_API uint32_t HP_CALL hibiki_v1_scene_world_count(HP_Scene *scene, uint64_t *out);
	HP_API uint32_t HP_CALL hibiki_v1_scene_selections(HP_Scene *scene, HP_Result **out);
	HP_API uint32_t HP_CALL hibiki_v1_scene_read_state(HP_Scene *scene, uint64_t world, HP_Result **out);
	HP_API uint32_t HP_CALL hibiki_v1_scene_advance(HP_Scene *scene, uint64_t world, const HP_Request *request, HP_Result **out);
	HP_API uint32_t HP_CALL hibiki_v1_scene_advance_all(HP_Scene *scene, const HP_Request *request, HP_Result **out);
	HP_API uint32_t HP_CALL hibiki_v1_scene_advance_batch(HP_Scene *scene, const uint64_t *indices, uint64_t count, const HP_Request *request, HP_Result **out);
	HP_API uint32_t HP_CALL hibiki_v1_scene_submit_input(HP_Scene *scene, uint64_t world, const HP_Text *channel, double value, HP_Result **out);
	HP_API uint32_t HP_CALL hibiki_v1_rigid_create(const HP_Properties *properties, const HP_Kinematics *initial, HP_Rigid **out);
	HP_API uint32_t HP_CALL hibiki_v1_rigid_destroy(HP_Rigid **handle);
	HP_API uint32_t HP_CALL hibiki_v1_rigid_read_state(HP_Rigid *body, HP_Result **out);
	HP_API uint32_t HP_CALL hibiki_v1_rigid_step(HP_Rigid *body, double dt, const HP_Loads *loads, const HP_Solver *solver, HP_Result **out);
	HP_API uint32_t HP_CALL hibiki_v1_result_count(HP_Result *r, uint64_t *out);
	HP_API uint32_t HP_CALL hibiki_v1_result_report_at(HP_Result *result, uint64_t index, HP_Report *out);
	HP_API uint32_t HP_CALL hibiki_v1_result_input_at(HP_Result *result, uint64_t index, HP_Input *out);
	HP_API uint32_t HP_CALL hibiki_v1_result_selection_at(HP_Result *result, uint64_t index, HP_Selection *out);
	HP_API uint32_t HP_CALL hibiki_v1_result_state_at(HP_Result *result, uint64_t index, HP_State *out);
	HP_API uint32_t HP_CALL hibiki_v1_result_position_at(HP_Result *result, uint64_t index, HP_Vec3 *out);
	HP_API uint32_t HP_CALL hibiki_v1_result_rigid_state_at(HP_Result *result, uint64_t index, HP_RigidState *out);
	HP_API uint32_t HP_CALL hibiki_v1_result_diagnostics_at(HP_Result *result, uint64_t index, HP_RigidDiagnostics *out);
	HP_API uint32_t HP_CALL hibiki_v1_result_iteration_at(HP_Result *result, uint64_t index, HP_Iteration *out);
	HP_API uint32_t HP_CALL hibiki_v1_result_destroy(HP_Result **handle);
	HP_API uint32_t HP_CALL hibiki_v1_last_error(HP_Text *out);
#ifdef __cplusplus
}
#endif
