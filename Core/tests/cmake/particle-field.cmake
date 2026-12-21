# Native test registration for the "particle-field" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_world_field_gather_tests tests/Fields/WorldFieldGatherTests.cpp)
target_link_libraries(liberafx_world_field_gather_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_world_field_gather_tests COMMAND liberafx_world_field_gather_tests)
