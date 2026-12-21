# Native test registration for the "scene-depth" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_scene_depth_collide_tests tests/Particles/SceneDepthCollideTests.cpp)
target_link_libraries(liberafx_scene_depth_collide_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_scene_depth_collide_tests COMMAND liberafx_scene_depth_collide_tests)
