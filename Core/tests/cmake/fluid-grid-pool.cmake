# Native test registration for the "fluid-grid-pool" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_fluid_grid_pool_tests tests/FluidGridPoolTests.cpp)
target_link_libraries(liberafx_fluid_grid_pool_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_fluid_grid_pool_tests COMMAND liberafx_fluid_grid_pool_tests)
