cmake_minimum_required(VERSION 4.4)
project(HibikiPhysicsConsumer LANGUAGES CXX)
find_package(HibikiPhysics CONFIG REQUIRED)
add_executable(hibiki_consumer main.cpp)
target_link_libraries(hibiki_consumer PRIVATE hibiki::physics)
enable_testing()
add_test(NAME consumer.version COMMAND hibiki_consumer)

add_executable(hibiki_plugin_consumer PluginConsumer.cpp)
target_link_libraries(hibiki_plugin_consumer PRIVATE hibiki::physics)
add_test(NAME consumer.plugin COMMAND hibiki_plugin_consumer)

add_executable(hibiki_analytic_geometry_example AnalyticGeometry.cpp)
target_link_libraries(hibiki_analytic_geometry_example PRIVATE hibiki::physics)
add_test(NAME consumer.geometry COMMAND hibiki_analytic_geometry_example)

add_executable(hibiki_contact_solver_example ContactSolver.cpp)
target_link_libraries(hibiki_contact_solver_example PRIVATE hibiki::physics)
add_test(NAME consumer.contact_solver COMMAND hibiki_contact_solver_example)

add_executable(hibiki_box_pose_example BoxPose.cpp)
target_link_libraries(hibiki_box_pose_example PRIVATE hibiki::physics)
add_test(NAME consumer.box-pose COMMAND hibiki_box_pose_example)

add_executable(hibiki_single_world_example SingleWorld.cpp)
target_link_libraries(hibiki_single_world_example PRIVATE hibiki::physics)
add_test(NAME consumer.single_world COMMAND hibiki_single_world_example)

add_executable(hibiki_world_batch_example WorldBatch.cpp)
target_link_libraries(hibiki_world_batch_example PRIVATE hibiki::physics)
add_test(NAME consumer.world_batch COMMAND hibiki_world_batch_example)

add_executable(hibiki_free_rigid_worlds_example FreeRigidWorlds.cpp)
target_link_libraries(hibiki_free_rigid_worlds_example PRIVATE hibiki::physics)
add_test(NAME consumer.free_rigid_worlds COMMAND hibiki_free_rigid_worlds_example)

add_executable(hibiki_external_plugin_example ExternalPlugin.cpp)
target_link_libraries(hibiki_external_plugin_example PRIVATE hibiki::physics)
add_test(NAME consumer.external_plugin.stop COMMAND hibiki_external_plugin_example stop)
add_test(NAME consumer.external_plugin.continue COMMAND hibiki_external_plugin_example continue)

add_executable(hibiki_narrow_phase_example NarrowPhase.cpp)
target_link_libraries(hibiki_narrow_phase_example PRIVATE hibiki::physics)
add_test(NAME consumer.narrow_phase COMMAND hibiki_narrow_phase_example)

add_executable(hibiki_visualization_example Visualization.cpp)
target_link_libraries(hibiki_visualization_example PRIVATE hibiki::physics)
add_test(NAME consumer.visualization COMMAND hibiki_visualization_example)

add_executable(hibiki_urdf_example UrdfSubset.cpp)
target_link_libraries(hibiki_urdf_example PRIVATE hibiki::physics)
if(MSVC)
    target_compile_options(hibiki_urdf_example PRIVATE /W4 /WX)
else()
    target_compile_options(hibiki_urdf_example PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME consumer.urdf_subset COMMAND hibiki_urdf_example)

add_executable(hibiki_world_snapshot_example WorldSnapshot.cpp)
target_link_libraries(hibiki_world_snapshot_example PRIVATE hibiki::physics)
add_test(NAME consumer.world_snapshot COMMAND hibiki_world_snapshot_example)
