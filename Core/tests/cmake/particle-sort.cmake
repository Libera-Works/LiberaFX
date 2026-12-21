# Native test registration for the "particle-sort" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_particle_sort_tests tests/Particles/ParticleSortTests.cpp)
target_link_libraries(liberafx_particle_sort_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_particle_sort_tests COMMAND liberafx_particle_sort_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_draw_rules_tests tests/Interop/InteropDrawRulesTests.cpp)
    target_link_libraries(liberafx_interop_draw_rules_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_draw_rules_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_draw_rules_tests COMMAND liberafx_interop_draw_rules_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/particle-sprite/cpu-sequence.json")
    else()
        add_test(NAME liberafx_interop_draw_rules_tests COMMAND liberafx_interop_draw_rules_tests)
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_interop_draw_rules_tests)
