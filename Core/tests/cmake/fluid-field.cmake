# Native test registration for the "fluid-field" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_world_field_fluids_tests tests/Fields/WorldFieldFluidsTests.cpp)
target_link_libraries(liberafx_world_field_fluids_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_world_field_fluids_tests COMMAND liberafx_world_field_fluids_tests)
