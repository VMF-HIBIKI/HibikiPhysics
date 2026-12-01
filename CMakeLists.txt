cmake_minimum_required(VERSION 4.4)
project(HibikiPhysics VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)
option(HIBIKI_BUILD_ACCEPTANCE "Build toolchain acceptance programs" ON)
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

add_library(hibiki_physics STATIC src/BuildInfo.cpp src/Plugin.cpp src/geometry/Geometry.cpp src/math/Math.cpp)
target_sources(hibiki_physics PRIVATE
	src/visualization/Visualization.cpp
	src/visualization/MemoryVisualizationSink.cpp
	src/visualization/JsonlVisualizationSink.cpp)
target_sources(hibiki_physics PRIVATE src/geometry/StacklessSpatialIndex.cpp)
add_library(hibiki::physics ALIAS hibiki_physics)
target_sources(hibiki_physics PRIVATE src/geometry/MortonSpatialIndex.cpp)
target_sources(hibiki_physics PRIVATE src/geometry/DenseSdfGrid.cpp)
set_target_properties(hibiki_physics PROPERTIES EXPORT_NAME physics)
target_compile_features(hibiki_physics PUBLIC cxx_std_20)
target_sources(hibiki_physics PRIVATE src/geometry/FourWaySpatialIndex.cpp)
target_sources(hibiki_physics PRIVATE src/geometry/SpatialIndex.cpp)
target_sources(hibiki_physics PRIVATE src/geometry/DiscreteShapes.cpp)
target_include_directories(hibiki_physics PUBLIC
	$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
	$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_definitions(hibiki_physics PRIVATE
	HIBIKI_VERSION="${PROJECT_VERSION}"
	HIBIKI_INTERNAL_ASSERTS=$<NOT:$<CONFIG:Release>>)
target_sources(hibiki_physics PRIVATE src/geometry/SolidMeshValidation.cpp)
target_sources(hibiki_physics PRIVATE src/geometry/HeightField.cpp)
target_sources(hibiki_physics PRIVATE src/geometry/SweepAndPrune.cpp)
target_sources(hibiki_physics PRIVATE src/geometry/IncrementalSpatialIndex.cpp)
if(MSVC)
	target_compile_options(hibiki_physics PRIVATE /W4 /WX)
else()
	target_compile_options(hibiki_physics PRIVATE -Wall -Wextra -Werror)
endif()

target_sources(hibiki_physics PRIVATE src/geometry/TriangleMeshQueries.cpp)
target_sources(hibiki_physics PRIVATE src/geometry/ClosedMeshSdf.cpp)
target_sources(hibiki_physics PRIVATE src/geometry/SdfBaker.cpp)
find_package(Threads REQUIRED)
target_sources(hibiki_physics PRIVATE src/geometry/BatchedOverlap.cpp)
target_link_libraries(hibiki_physics PRIVATE Threads::Threads)
target_sources(hibiki_physics PRIVATE src/geometry/FilteredSpatialIndex.cpp)
target_sources(hibiki_physics PRIVATE src/core/SceneCompiler.cpp src/core/WorkStealingThreadPool.cpp src/world/World.cpp src/world/BatchScheduler.cpp src/world/StepFlow.cpp src/world/DomainRandomizationProtocol.cpp)

target_sources(hibiki_physics PRIVATE src/core/SceneCompiler.cpp src/core/WorkStealingThreadPool.cpp src/world/World.cpp src/world/BatchScheduler.cpp src/world/StepFlow.cpp src/world/ContactCacheProtocol.cpp)
target_sources(hibiki_physics PRIVATE
	src/assets/IntermediateScene.cpp
	src/assets/SceneFormatAdapter.cpp
	src/assets/XmlSubsetReader.cpp
	src/assets/UrdfSubsetAdapter.cpp
	src/dynamics/RigidBody.cpp
	src/dynamics/FreeRigidPotential.cpp
	src/solver/FreeRigidNewton.cpp)
target_sources(hibiki_physics PRIVATE
	src/collision/narrow_phase/NarrowPhase.cpp
	src/collision/narrow_phase/AnalyticContacts.cpp
	src/collision/narrow_phase/BoxBox.cpp
	src/collision/narrow_phase/ContactManifold.cpp)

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
	add_subdirectory(tests/dynamics)
	add_subdirectory(tests/collision)
endif()
