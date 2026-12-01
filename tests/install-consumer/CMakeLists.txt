cmake_minimum_required(VERSION 4.4)
project(HibikiPhysicsInstalledTests LANGUAGES CXX)
find_package(HibikiPhysics CONFIG REQUIRED)
enable_testing()

add_executable(hibiki_domain_randomization DomainRandomizationProtocol.cpp)
target_link_libraries(hibiki_domain_randomization PRIVATE hibiki::physics)
if(MSVC)
    target_compile_options(hibiki_domain_randomization PRIVATE /W4 /WX)
endif()
add_test(NAME world.domain_randomization COMMAND hibiki_domain_randomization)

add_executable(hibiki_joint_actuator JointActuatorProtocol.cpp)
target_link_libraries(hibiki_joint_actuator PRIVATE hibiki::physics)
add_test(NAME joint.actuator_protocol COMMAND hibiki_joint_actuator)

add_executable(hibiki_spatial_benchmark SpatialBenchmark.cpp)
target_link_libraries(hibiki_spatial_benchmark PRIVATE hibiki::physics)
target_compile_definitions(hibiki_spatial_benchmark PRIVATE
    HIBIKI_EXPERIMENT_BUILD="$<CONFIG>"
    HIBIKI_EXPERIMENT_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
if(WIN32)
    target_link_libraries(hibiki_spatial_benchmark PRIVATE psapi)
endif()
add_test(NAME spatial.benchmark_smoke COMMAND hibiki_spatial_benchmark --smoke)

add_executable(hibiki_dense_sdf_grid DenseSdfGrid.cpp)
target_link_libraries(hibiki_dense_sdf_grid PRIVATE hibiki::physics)
add_test(NAME geometry.dense_sdf_grid COMMAND hibiki_dense_sdf_grid)

add_executable(hibiki_morton_spatial_index MortonSpatialIndex.cpp)
target_link_libraries(hibiki_morton_spatial_index PRIVATE hibiki::physics)
add_test(NAME geometry.morton_spatial_index COMMAND hibiki_morton_spatial_index)

add_executable(hibiki_extended_shapes ExtendedShapes.cpp)
target_link_libraries(hibiki_extended_shapes PRIVATE hibiki::physics)
add_test(NAME geometry.extended COMMAND hibiki_extended_shapes)

add_subdirectory(../../examples/install-consumer examples)
add_executable(hibiki_triangle_queries TriangleMeshQueries.cpp)
target_link_libraries(hibiki_triangle_queries PRIVATE hibiki::physics)
add_test(NAME geometry.triangle_queries COMMAND hibiki_triangle_queries)

add_executable(hibiki_closed_mesh_sdf ClosedMeshSdf.cpp)
target_link_libraries(hibiki_closed_mesh_sdf PRIVATE hibiki::physics)
add_test(NAME geometry.closed_mesh_sdf COMMAND hibiki_closed_mesh_sdf)

add_executable(hibiki_plugin_lifecycle PluginLifecycle.cpp)
target_link_libraries(hibiki_plugin_lifecycle PRIVATE hibiki::physics)
add_test(NAME plugin.lifecycle COMMAND hibiki_plugin_lifecycle)

add_executable(hibiki_stackless_spatial_index StacklessSpatialIndex.cpp)
target_link_libraries(hibiki_stackless_spatial_index PRIVATE hibiki::physics)
add_test(NAME geometry.stackless_spatial_index COMMAND hibiki_stackless_spatial_index)

add_executable(hibiki_capability_registration CapabilityRegistration.cpp)
target_link_libraries(hibiki_capability_registration PRIVATE hibiki::physics)
add_test(NAME plugin.registration COMMAND hibiki_capability_registration)

add_executable(hibiki_discrete_shapes DiscreteShapes.cpp)
target_link_libraries(hibiki_discrete_shapes PRIVATE hibiki::physics)
add_test(NAME geometry.discrete COMMAND hibiki_discrete_shapes)

add_executable(hibiki_provider_factories ProviderFactories.cpp)
target_link_libraries(hibiki_provider_factories PRIVATE hibiki::physics)
add_test(NAME plugin.factories COMMAND hibiki_provider_factories)

add_executable(hibiki_spatial_index SpatialIndex.cpp)
target_link_libraries(hibiki_spatial_index PRIVATE hibiki::physics)
add_test(NAME geometry.spatial_index COMMAND hibiki_spatial_index)

add_executable(hibiki_four_way_spatial_index FourWaySpatialIndex.cpp)
target_link_libraries(hibiki_four_way_spatial_index PRIVATE hibiki::physics)
add_test(NAME spatial.four_way COMMAND hibiki_four_way_spatial_index)

add_executable(hibiki_provider_graph ProviderGraph.cpp)
target_link_libraries(hibiki_provider_graph PRIVATE hibiki::physics)
add_test(NAME plugin.graph COMMAND hibiki_provider_graph)

add_executable(hibiki_solid_validation SolidMeshValidation.cpp)
target_link_libraries(hibiki_solid_validation PRIVATE hibiki::physics)
add_test(NAME geometry.solid_validation COMMAND hibiki_solid_validation)

add_executable(hibiki_geometry_plugin GeometryPlugin.cpp)
target_link_libraries(hibiki_geometry_plugin PRIVATE hibiki::physics)
add_test(NAME plugin.geometry COMMAND hibiki_geometry_plugin)

add_executable(hibiki_analytic_shapes AnalyticShapes.cpp)
target_link_libraries(hibiki_analytic_shapes PRIVATE hibiki::physics)
add_test(NAME geometry.analytic COMMAND hibiki_analytic_shapes)

add_executable(hibiki_sweep_and_prune SweepAndPrune.cpp)
target_link_libraries(hibiki_sweep_and_prune PRIVATE hibiki::physics)
add_test(NAME spatial.sweep_and_prune COMMAND hibiki_sweep_and_prune)

add_executable(hibiki_incremental_spatial_index IncrementalSpatialIndex.cpp)
target_link_libraries(hibiki_incremental_spatial_index PRIVATE hibiki::physics)
add_test(NAME spatial.incremental COMMAND hibiki_incremental_spatial_index)

add_executable(hibiki_height_field HeightField.cpp)
target_link_libraries(hibiki_height_field PRIVATE hibiki::physics)
add_test(NAME geometry.height_field COMMAND hibiki_height_field)

add_executable(hibiki_filtered_spatial FilteredSpatialIndex.cpp)
target_link_libraries(hibiki_filtered_spatial PRIVATE hibiki::physics)
add_test(NAME spatial.filtered COMMAND hibiki_filtered_spatial)

add_executable(hibiki_query_metadata ../../experiments/spatial/query-metadata/QueryMetadata.cpp)
target_link_libraries(hibiki_query_metadata PRIVATE hibiki::physics)

add_executable(hibiki_sdf_baker SdfBaker.cpp)
target_link_libraries(hibiki_sdf_baker PRIVATE hibiki::physics)
add_test(NAME sdf.baker COMMAND hibiki_sdf_baker)

add_executable(hibiki_batch_overlap BatchedOverlap.cpp)
target_link_libraries(hibiki_batch_overlap PRIVATE hibiki::physics)
add_test(NAME spatial.batch COMMAND hibiki_batch_overlap)

add_executable(hibiki_sdf_accuracy SdfAccuracy.cpp)
target_link_libraries(hibiki_sdf_accuracy PRIVATE hibiki::physics)
target_compile_definitions(hibiki_sdf_accuracy PRIVATE
    HIBIKI_EXPERIMENT_BUILD="$<CONFIG>"
    HIBIKI_EXPERIMENT_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
if(WIN32)
    target_link_libraries(hibiki_sdf_accuracy PRIVATE psapi)
endif()
add_test(NAME sdf.plate_accuracy_smoke COMMAND hibiki_sdf_accuracy 2.5 0.5)

add_executable(hibiki_scene_compilation SceneCompilation.cpp)
target_link_libraries(hibiki_scene_compilation PRIVATE hibiki::physics)
foreach(case IN ITEMS compile capabilities immutability lifecycle coexistence flow_layout)
    add_test(NAME scene.${case} COMMAND hibiki_scene_compilation ${case})
endforeach()

add_executable(hibiki_work_stealing_scheduler WorkStealingScheduler.cpp)
target_link_libraries(hibiki_work_stealing_scheduler PRIVATE hibiki::physics)
if(WIN32)
    target_link_libraries(hibiki_work_stealing_scheduler PRIVATE psapi)
endif()
foreach(case IN ITEMS contract exception reentry lifecycle stress)
    add_test(NAME scheduler.${case} COMMAND hibiki_work_stealing_scheduler ${case})
    set_tests_properties(scheduler.${case} PROPERTIES TIMEOUT 45)
endforeach()
set_tests_properties(scheduler.stress PROPERTIES LABELS stress TIMEOUT 180)

add_executable(hibiki_world_advancement WorldAdvancement.cpp)
target_link_libraries(hibiki_world_advancement PRIVATE hibiki::physics)
foreach(case IN ITEMS isolation advance scheduler inputs flow rollback work_stealing)
    add_test(NAME world.${case} COMMAND hibiki_world_advancement ${case})
endforeach()
set_tests_properties(world.scheduler world.work_stealing PROPERTIES TIMEOUT 45)

add_executable(hibiki_narrow_phase_consumer NarrowPhase.cpp)
target_link_libraries(hibiki_narrow_phase_consumer PRIVATE hibiki::physics)
add_test(NAME collision.pipeline COMMAND hibiki_narrow_phase_consumer pipeline)
add_test(NAME collision.plugin COMMAND hibiki_narrow_phase_consumer plugin)

find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
add_executable(hibiki_visualization_tests Visualization.cpp)
target_link_libraries(hibiki_visualization_tests PRIVATE hibiki::physics)
foreach(case IN ITEMS geometry shape_validation mesh_snapshot pose filter retention validation schema scopes replace io boundary)
    add_test(NAME visualization.${case} COMMAND hibiki_visualization_tests ${case})
endforeach()
add_test(NAME visualization.roundtrip COMMAND Python3::Interpreter
    "${CMAKE_CURRENT_SOURCE_DIR}/visualization_roundtrip.py" roundtrip $<TARGET_FILE:hibiki_visualization_tests>)
add_test(NAME visualization.external COMMAND Python3::Interpreter
    "${CMAKE_CURRENT_SOURCE_DIR}/visualization_roundtrip.py" external $<TARGET_FILE:hibiki_visualization_example>)
add_test(NAME visualization.optimized_rejection COMMAND Python3::Interpreter -O
    "${CMAKE_CURRENT_SOURCE_DIR}/visualization_roundtrip.py" optimized_rejection
    $<TARGET_FILE:hibiki_visualization_tests> $<TARGET_FILE:hibiki_visualization_example>)

add_executable(hibiki_scene_import SceneImport.cpp)
target_link_libraries(hibiki_scene_import PRIVATE hibiki::physics)
if(MSVC)
    target_compile_options(hibiki_scene_import PRIVATE /W4 /WX)
else()
    target_compile_options(hibiki_scene_import PRIVATE -Wall -Wextra -Werror)
endif()
foreach(case IN ITEMS pendulum slider branch native rpy topology fields xml resources plugin)
    add_test(NAME scene_import.${case} COMMAND hibiki_scene_import ${case})
endforeach()

add_executable(hibiki_contact_cache_protocol ContactCacheProtocol.cpp)
target_link_libraries(hibiki_contact_cache_protocol PRIVATE hibiki::physics)
add_test(NAME plugin.contact_cache COMMAND hibiki_contact_cache_protocol)

add_executable(hibiki_world_snapshot WorldSnapshot.cpp)
target_link_libraries(hibiki_world_snapshot PRIVATE hibiki::physics)
foreach(case IN ITEMS reset replay incompatible corrupt extension lifetime participant_preflight codec_default_version)
    add_test(NAME snapshot.${case} COMMAND hibiki_world_snapshot ${case})
endforeach()
foreach(case IN ITEMS write read)
    add_test(NAME snapshot.process_${case}
        COMMAND hibiki_world_snapshot ${case} "${CMAKE_CURRENT_BINARY_DIR}/world-snapshot.bin")
endforeach()
set_tests_properties(snapshot.process_write PROPERTIES FIXTURES_SETUP snapshot_file)
set_tests_properties(snapshot.process_read PROPERTIES FIXTURES_REQUIRED snapshot_file)

add_executable(hibiki_continuous_collision ContinuousCollisionProtocol.cpp)
target_link_libraries(hibiki_continuous_collision PRIVATE hibiki::physics)
add_test(NAME collision.continuous COMMAND hibiki_continuous_collision)

add_executable(hibiki_sensor_protocol SensorProtocol.cpp)
target_link_libraries(hibiki_sensor_protocol PRIVATE hibiki::physics)
if(MSVC)
    target_compile_options(hibiki_sensor_protocol PRIVATE /W4 /WX)
endif()
add_test(NAME sensor.protocol COMMAND hibiki_sensor_protocol)

add_executable(hibiki_multibody_installed MultibodyKinematics.cpp)
target_link_libraries(hibiki_multibody_installed PRIVATE hibiki::physics)
if(MSVC)
    target_compile_options(hibiki_multibody_installed PRIVATE /W4 /WX)
else()
    target_compile_options(hibiki_multibody_installed PRIVATE -Wall -Wextra -Werror)
endif()
add_test(NAME kinematics.installed_plugin COMMAND hibiki_multibody_installed)
