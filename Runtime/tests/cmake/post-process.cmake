# Native test registration for the "post-process" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_post_process_tests tests/PostProcessTests.cpp)
target_link_libraries(liberafx_post_process_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_post_process_tests COMMAND liberafx_post_process_tests)
