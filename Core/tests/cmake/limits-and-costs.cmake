# Native test registration for the "limits-and-costs" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_statistics_tests tests/StatisticsTests.cpp)
target_link_libraries(liberafx_statistics_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_statistics_tests COMMAND liberafx_statistics_tests)
