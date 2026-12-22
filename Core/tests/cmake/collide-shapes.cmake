# Native test registration for the "collide-shapes" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_collide_node_tests tests/Collision/CollideNodeTests.cpp)
target_link_libraries(liberafx_collide_node_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_collide_node_tests COMMAND liberafx_collide_node_tests)
