# Native test registration for the "sprite-material" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_particle_sprite_tests tests/ParticleSpriteTests.cpp)
target_link_libraries(liberafx_particle_sprite_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_particle_sprite_tests COMMAND liberafx_particle_sprite_tests)
