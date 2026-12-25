# Native test registration for the "surface-edges" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_surface_edges_tests tests/Topology/SurfaceEdgesTests.cpp)
target_link_libraries(liberafx_surface_edges_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_surface_edges_tests COMMAND liberafx_surface_edges_tests)
