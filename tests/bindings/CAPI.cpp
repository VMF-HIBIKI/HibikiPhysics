#include <HibikiPhysics/CAPI.h>
#include <cstring>
#include <cstdio>
#include <string>

#define CHECK(expression)                                                 \
	do                                                                    \
	{                                                                     \
		if (!(expression))                                                \
		{                                                                 \
			std::fprintf(stderr, "line %d: %s\n", __LINE__, #expression); \
			return 1;                                                     \
		}                                                                 \
	} while (false)
int main()
{
	CHECK(hibiki_v1_abi_version() == 0x10000);
	HP_Scene  *scene = nullptr;
	HP_Result *result = nullptr;
	HP_Vec3	   point{1, 0, 0};
	HP_World   world{sizeof(HP_World), &point, 1, 1};
	HP_Config  config{sizeof(HP_Config), &point, 1, &world, 1, nullptr, 0, HP_Scheduler_Sequential, 1};
	CHECK(hibiki_v1_scene_compile(&config, nullptr) == HP_Error_InvalidArgument);
	config.struct_size = 8;
	CHECK(hibiki_v1_scene_compile(&config, &scene) == HP_Error_InvalidArgument && !scene);
	config.struct_size = sizeof(config);
	CHECK(hibiki_v1_scene_compile(&config, &scene) == 0);
	HP_Request step{sizeof(step), HP_Kind_StepBy, 1};
	uint64_t   duplicate[] = {0, 0};
	CHECK(hibiki_v1_scene_advance_batch(scene, duplicate, 2, &step, &result) == HP_Error_InvalidArgument && !result);
	CHECK(hibiki_v1_scene_advance(scene, 1, &step, &result) == HP_Error_OutOfRange);
	CHECK(hibiki_v1_scene_advance(scene, 0, &step, nullptr) == HP_Error_InvalidArgument);
	std::string channel(4096, 'a');
	HP_Text		name{sizeof(name), channel.data(), channel.size()};
	CHECK(hibiki_v1_scene_submit_input(scene, 0, &name, 1, &result) == 0);
	HP_Input input{sizeof(input)};
	CHECK(hibiki_v1_result_input_at(result, 0, &input) == 0 && input.has_error);
	CHECK(input.error.source.length == channel.size() && std::memcmp(input.error.source.data, channel.data(), channel.size()) == 0);
	CHECK(hibiki_v1_result_destroy(&result) == 0);
	CHECK(hibiki_v1_scene_advance(scene, 0, &step, &result) == 0);
	CHECK(hibiki_v1_scene_destroy(&scene) == 0 && !scene && hibiki_v1_scene_destroy(&scene) == 0);
	HP_Report report{};
	CHECK(hibiki_v1_result_report_at(result, 0, &report) == HP_Error_InvalidArgument);
	report.struct_size = sizeof(report);
	CHECK(hibiki_v1_result_report_at(result, 1, &report) == HP_Error_OutOfRange);
	CHECK(hibiki_v1_result_input_at(result, 0, &input) == HP_Error_InvalidArgument);
	CHECK(hibiki_v1_result_report_at(result, 0, &report) == 0 && report.status == HP_Status_Accepted && report.committed_time == 1 && report.accepted_steps == 1);
	CHECK(hibiki_v1_result_destroy(&result) == 0 && !result && hibiki_v1_result_destroy(&result) == 0);
	HP_Properties properties{sizeof(properties), 1, {0, 0, 0}, {1, 0, 0, 0, 1, 0, 0, 0, 1}};
	HP_Kinematics state{sizeof(state), {0, 0, 0}, {0, 0, 0, 1}, {0, 0, 0}, {0, 0, 0}};
	HP_Rigid	 *body = nullptr;
	CHECK(hibiki_v1_rigid_create(&properties, &state, &body) == 0);
	HP_Loads  loads{sizeof(loads), {0, 0, -10}, {0, 0, 0}, {0, 0, 0}};
	HP_Solver solver{sizeof(solver), 1e-10, 32, 1e-4, 0.5, 24, 0x1p-24, 1e-6, 10, 12, 1};
	CHECK(hibiki_v1_rigid_step(body, 0.1, &loads, &solver, &result) == 0);
	HP_RigidDiagnostics diagnostics{sizeof(diagnostics)};
	CHECK(hibiki_v1_result_diagnostics_at(result, 0, &diagnostics) == 0 && diagnostics.status == HP_RigidStatus_Converged && diagnostics.step_size == 0.1);
	CHECK(hibiki_v1_result_destroy(&result) == 0 && hibiki_v1_rigid_read_state(body, &result) == 0);
	CHECK(hibiki_v1_rigid_destroy(&body) == 0 && !body);
	HP_RigidState after{sizeof(after)};
	CHECK(hibiki_v1_result_rigid_state_at(result, 0, &after) == 0 && after.kinematics.linear_velocity[2] == -1);
	CHECK(hibiki_v1_result_destroy(&result) == 0);
}
