# Native test registration for the "runtime-profiling" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_runtime_profile_tests tests/Host/RuntimeProfileTests.cpp)
target_link_libraries(liberafx_runtime_profile_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_runtime_profile_tests COMMAND liberafx_runtime_profile_tests)
add_executable(liberafx_profile_recorder_tests tests/Host/ProfileRecorderTests.cpp)
target_link_libraries(liberafx_profile_recorder_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_profile_recorder_tests COMMAND liberafx_profile_recorder_tests)
