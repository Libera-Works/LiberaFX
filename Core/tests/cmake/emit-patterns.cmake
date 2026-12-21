# Native test registration for the "emit-patterns" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #257: the ElementHits and BulletHell samples (batch fixtures) placed once and driven by signals and game points.
# Run it by hand with --timings for the milliseconds-per-frame comparison in docs/site/emit-without-new-effects.md.
add_executable(liberafx_emit_pattern_tests tests/Particles/EmitPatternTests.cpp)
target_link_libraries(liberafx_emit_pattern_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_emit_pattern_fixture_tests
        COMMAND liberafx_emit_pattern_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
endif()
liberafx_fixture_tests(liberafx_emit_pattern_fixture_tests)
