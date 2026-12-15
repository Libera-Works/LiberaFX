# Native test registration for the "bake" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_bake_tests tests/BakeTests.cpp)
target_link_libraries(liberafx_bake_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_bake_tests COMMAND liberafx_bake_tests)
