cmake_minimum_required(VERSION 4.4)
project(HibikiPhysics VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)
option(HIBIKI_BUILD_ACCEPTANCE "Build toolchain acceptance programs" ON)
option(HIBIKI_BUILD_C_API "Build the local Python C ABI bridge" OFF)
option(HIBIKI_ASAN "Instrument the build with AddressSanitizer" OFF)
set(HIBIKI_SOURCE_ARCHIVES "" CACHE PATH "Verified dependency archive directory")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION OFF)
set(BUILD_SHARED_LIBS OFF)

if(MSVC)
	set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<AND:$<CONFIG:Debug>,$<NOT:$<BOOL:${HIBIKI_ASAN}>>>:Debug>DLL")
	add_compile_options(/Zi /EHsc /GR)
	add_link_options(/DEBUG /INCREMENTAL:NO)
	if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
		add_compile_options(/clang:-fno-fast-math /clang:-ffp-contract=off /clang:-march=x86-64)
		if(HIBIKI_ASAN)
			add_compile_options(/fsanitize=address /Od /clang:-fno-omit-frame-pointer)
		endif()
	elseif(HIBIKI_ASAN)
		message(FATAL_ERROR "The ASan preset selects clang-cl")
	else()
		add_compile_options(/fp:strict)
	endif()
else()
	add_compile_options(-g -fno-fast-math -ffp-contract=off)
	if(HIBIKI_ASAN)
		add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
		add_link_options(-fsanitize=address)
	endif()
endif()

add_library(hibiki_objects OBJECT
	src/BuildInfo.cpp src/Plugin.cpp src/SensorProtocol.cpp src/geometry/Geometry.cpp src/math/Math.cpp
	src/geometry/StacklessSpatialIndex.cpp src/geometry/MortonSpatialIndex.cpp
	src/geometry/DenseSdfGrid.cpp src/geometry/FourWaySpatialIndex.cpp
	src/geometry/SpatialIndex.cpp src/geometry/DiscreteShapes.cpp
	src/geometry/SolidMeshValidation.cpp src/geometry/HeightField.cpp
	src/geometry/SweepAndPrune.cpp src/geometry/IncrementalSpatialIndex.cpp
	src/geometry/TriangleMeshQueries.cpp src/geometry/ClosedMeshSdf.cpp
	src/geometry/SdfBaker.cpp src/geometry/BatchedOverlap.cpp src/geometry/FilteredSpatialIndex.cpp
	src/geometry/ContinuousCollisionProtocol.cpp
	src/core/SceneCompiler.cpp src/core/WorkStealingThreadPool.cpp
	src/world/World.cpp src/world/BatchScheduler.cpp src/world/StepFlow.cpp
	src/world/DomainRandomizationProtocol.cpp src/world/ContactCacheProtocol.cpp
	src/world/Snapshot.cpp src/world/WorldSnapshot.cpp
	src/visualization/Visualization.cpp src/visualization/MemoryVisualizationSink.cpp src/visualization/JsonlVisualizationSink.cpp
	src/assets/IntermediateScene.cpp src/assets/SceneFormatAdapter.cpp src/assets/XmlSubsetReader.cpp src/assets/UrdfSubsetAdapter.cpp
	src/dynamics/RigidBody.cpp src/dynamics/FreeRigidPotential.cpp src/solver/FreeRigidNewton.cpp
	src/collision/narrow_phase/NarrowPhase.cpp src/collision/narrow_phase/AnalyticContacts.cpp
	src/collision/narrow_phase/BoxBox.cpp src/collision/narrow_phase/ContactManifold.cpp)
target_include_directories(hibiki_objects PRIVATE include)
target_compile_definitions(hibiki_objects PRIVATE
	HIBIKI_VERSION="${PROJECT_VERSION}"
	HIBIKI_INTERNAL_ASSERTS=$<NOT:$<CONFIG:Release>>)
if(MSVC)
	target_compile_options(hibiki_objects PRIVATE /W4 /WX)
else()
	target_compile_options(hibiki_objects PRIVATE -Wall -Wextra -Werror)
endif()
find_package(Threads REQUIRED)
target_link_libraries(hibiki_objects PRIVATE Threads::Threads)

# The digest describes the compiled objects, excluding the digest translation unit.
set(identity_dir "${CMAKE_CURRENT_BINARY_DIR}/identity/$<CONFIG>")
file(GENERATE OUTPUT "${identity_dir}/objects.txt" CONTENT "$<JOIN:$<TARGET_OBJECTS:hibiki_objects>,\n>")
add_custom_command(OUTPUT "${identity_dir}/BuildIdentity.cpp"
	COMMAND "${CMAKE_COMMAND}" "-DIDENTITY_DIR=${identity_dir}"
		"-DTOOLCHAIN=${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}-$<CONFIG>"
		-P "${PROJECT_SOURCE_DIR}/cmake/BuildIdentity.cmake"
	DEPENDS $<TARGET_OBJECTS:hibiki_objects> "${identity_dir}/objects.txt" cmake/BuildIdentity.cmake
	VERBATIM)
add_library(hibiki_physics STATIC $<TARGET_OBJECTS:hibiki_objects> "${identity_dir}/BuildIdentity.cpp")
add_library(hibiki::physics ALIAS hibiki_physics)
target_sources(hibiki_objects PRIVATE src/JointActuatorProtocol.cpp)
set_target_properties(hibiki_physics PROPERTIES EXPORT_NAME physics)
target_compile_features(hibiki_physics PUBLIC cxx_std_20)
target_include_directories(hibiki_physics PUBLIC
	$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
	$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(hibiki_physics PRIVATE Threads::Threads)
target_sources(hibiki_objects PRIVATE
	src/kinematics/MultibodyKinematics.cpp
	src/kinematics/KinematicsDiagnostics.cpp
	src/dynamics/FreeRigidScene.cpp
	src/solver/ContactKinematics.cpp
	src/solver/ContactLinearSolve.cpp
	src/solver/ContactNewton.cpp
	src/solver/SemismoothContactSolver.cpp)

if(HIBIKI_BUILD_C_API)
	set_target_properties(hibiki_physics PROPERTIES POSITION_INDEPENDENT_CODE ON)
	set(bridge_header "${PROJECT_BINARY_DIR}/BridgeSource.h")
	add_custom_target(hibiki_bridge_source
		COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${bridge_header}" -P "${PROJECT_SOURCE_DIR}/cmake/BridgeSource.cmake"
		WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" BYPRODUCTS "${bridge_header}" VERBATIM)
	add_library(hibiki_capi SHARED src/bindings/CAPI.cpp)
	add_dependencies(hibiki_capi hibiki_bridge_source)
	target_include_directories(hibiki_capi PRIVATE "${PROJECT_BINARY_DIR}")
	target_compile_definitions(hibiki_capi PRIVATE HIBIKI_CAPI_EXPORTS
		HP_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
		HP_BUILD_TYPE="$<CONFIG>" HP_ASAN=$<BOOL:${HIBIKI_ASAN}>)
	target_link_libraries(hibiki_capi PRIVATE hibiki::physics)
	install(TARGETS hibiki_capi RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
		LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
	if(BUILD_TESTING)
		add_executable(hibiki_capi_test tests/bindings/CAPI.cpp)
		target_include_directories(hibiki_capi_test PRIVATE include)
		target_link_libraries(hibiki_capi_test PRIVATE hibiki_capi)
		add_test(NAME bindings.capi COMMAND hibiki_capi_test)
	endif()
endif()

if(BUILD_TESTING)
	add_executable(hibiki_stackless_traversal tests/spatial/StacklessTraversal.cpp)
	target_include_directories(hibiki_stackless_traversal PRIVATE src/geometry)
	target_link_libraries(hibiki_stackless_traversal PRIVATE hibiki::physics)
	add_test(NAME geometry.stackless_traversal COMMAND hibiki_stackless_traversal)

	add_executable(hibiki_scheduler_startup tests/scheduler/PoolStartup.cpp src/core/WorkStealingThreadPool.cpp)
	target_include_directories(hibiki_scheduler_startup PRIVATE include)
	target_compile_definitions(hibiki_scheduler_startup PRIVATE HIBIKI_TEST_POOL_STARTUP)
	target_link_libraries(hibiki_scheduler_startup PRIVATE Threads::Threads)
	add_test(NAME scheduler.startup_rollback COMMAND hibiki_scheduler_startup)
	set_tests_properties(scheduler.startup_rollback PROPERTIES TIMEOUT 30)

	if(NOT HIBIKI_ASAN)
		add_executable(hibiki_scheduler_allocations tests/scheduler/SchedulerAllocations.cpp)
		target_link_libraries(hibiki_scheduler_allocations PRIVATE hibiki::physics)
		add_test(NAME scheduler.allocations COMMAND hibiki_scheduler_allocations)
		set_tests_properties(scheduler.allocations PROPERTIES TIMEOUT 45)
	endif()
endif()

install(TARGETS hibiki_physics EXPORT HibikiPhysicsTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} FILES_MATCHING PATTERN "*.h")
install(EXPORT HibikiPhysicsTargets NAMESPACE hibiki:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HibikiPhysics)
configure_package_config_file(cmake/HibikiPhysicsConfig.cmake.in
	"${PROJECT_BINARY_DIR}/HibikiPhysicsConfig.cmake"
	INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HibikiPhysics)
write_basic_package_version_file("${PROJECT_BINARY_DIR}/HibikiPhysicsConfigVersion.cmake"
	VERSION ${PROJECT_VERSION} COMPATIBILITY SameMajorVersion)
install(FILES "${PROJECT_BINARY_DIR}/HibikiPhysicsConfig.cmake"
	"${PROJECT_BINARY_DIR}/HibikiPhysicsConfigVersion.cmake"
	DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/HibikiPhysics)

if(HIBIKI_BUILD_ACCEPTANCE)
	include(cmake/Dependencies.cmake)
	hibiki_declare_dependencies("${HIBIKI_SOURCE_ARCHIVES}")
	hibiki_dependency_options()
	include(FetchContent)
	FetchContent_MakeAvailable(googletest eigen spdlog benchmark)
	if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
		# Read the UTF-8 test dependencies consistently on localized Windows installations.
		add_compile_options(/utf-8)
	endif()
	add_executable(hibiki_scheduler_benchmark benchmarks/BatchScheduler.cpp)
	target_link_libraries(hibiki_scheduler_benchmark PRIVATE hibiki::physics benchmark::benchmark_main)
	if(BUILD_TESTING)
		add_test(NAME scheduler.benchmark_smoke COMMAND hibiki_scheduler_benchmark)
		set_tests_properties(scheduler.benchmark_smoke PROPERTIES ENVIRONMENT "HIBIKI_SCHEDULER_SMOKE=1" TIMEOUT 30)
	endif()
	add_subdirectory(tests/toolchain)
	add_subdirectory(tests/math)
	add_subdirectory(tests/kinematics)
	add_subdirectory(tests/dynamics)
	add_subdirectory(tests/collision)
	add_subdirectory(tests/contact)
endif()
