# Native test registration for the "sprite-material" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_particle_sprite_tests tests/Renderer/Sprite/ParticleSpriteTests.cpp)
target_link_libraries(liberafx_particle_sprite_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_particle_sprite_tests COMMAND liberafx_particle_sprite_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/particle-sprite/sequence.bin" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/particle-sprite/composition.bin")
else()
    add_test(NAME liberafx_particle_sprite_tests COMMAND liberafx_particle_sprite_tests)
endif()
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_draw_batches_tests tests/Renderer/DrawBatchesTests.cpp)
    target_link_libraries(liberafx_draw_batches_tests PRIVATE liberafx_runtime liberafx_native)
    target_compile_features(liberafx_draw_batches_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_draw_batches_tests COMMAND liberafx_draw_batches_tests)
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_particle_sprite_tests)
