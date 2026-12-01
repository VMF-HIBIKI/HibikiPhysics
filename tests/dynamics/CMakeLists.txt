add_executable(hibiki_free_rigid_tests
	RigidBodyTests.cpp
	FreeRigidDerivativeTests.cpp
	FreeRigidNewtonTests.cpp
	FreeRigidSceneTests.cpp
	FreeRigidTrajectoryTests.cpp)
target_link_libraries(hibiki_free_rigid_tests PRIVATE hibiki::physics Eigen3::Eigen GTest::gtest_main)
if(MSVC)
	target_compile_options(hibiki_free_rigid_tests PRIVATE /W4 /WX)
else()
	target_compile_options(hibiki_free_rigid_tests PRIVATE -Wall -Wextra -Werror)
endif()
include(GoogleTest)
gtest_discover_tests(hibiki_free_rigid_tests DISCOVERY_MODE PRE_TEST)
