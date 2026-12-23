# Native test registration for the "limits-and-costs" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_statistics_tests tests/Host/StatisticsTests.cpp)
target_link_libraries(liberafx_statistics_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_statistics_tests COMMAND liberafx_statistics_tests)
add_executable(liberafx_instance_limit_tests tests/Host/InstanceLimitTests.cpp)
target_link_libraries(liberafx_instance_limit_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_instance_limit_tests COMMAND liberafx_instance_limit_tests)
add_executable(liberafx_late_work_tests tests/Host/LateWorkTests.cpp)
target_link_libraries(liberafx_late_work_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_late_work_tests COMMAND liberafx_late_work_tests)
