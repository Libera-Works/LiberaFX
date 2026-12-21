# Native test registration for the "particle-goal" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_particle_goal_tests tests/Particles/ParticleGoalTests.cpp)
    target_link_libraries(liberafx_particle_goal_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_particle_goal_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_particle_goal_tests COMMAND liberafx_particle_goal_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/goal")
    else()
        add_test(NAME liberafx_particle_goal_tests COMMAND liberafx_particle_goal_tests)
    endif()
    set_tests_properties(liberafx_particle_goal_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_particle_goal_tests)
