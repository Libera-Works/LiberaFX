# Native test registration for the "spawn-timing" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_spawn_timing_tests tests/SpawnTimingTests.cpp)
    target_link_libraries(liberafx_spawn_timing_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_spawn_timing_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_spawn_timing_tests COMMAND liberafx_spawn_timing_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spawn-timing")
    else()
        add_test(NAME liberafx_spawn_timing_tests COMMAND liberafx_spawn_timing_tests)
    endif()
    set_tests_properties(liberafx_spawn_timing_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_spawn_timing_tests)
