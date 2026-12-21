# Native test registration for the "finish" feature (Tools/test-features.json, #290).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_finish_tests tests/Host/FinishTests.cpp)
target_link_libraries(liberafx_finish_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_finish_tests COMMAND liberafx_finish_tests)
