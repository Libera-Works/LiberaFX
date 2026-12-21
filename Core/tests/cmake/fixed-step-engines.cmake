# Native test registration for the "fixed-step-engines" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_fixed_step_tests tests/FixedStepTests.cpp)
    target_link_libraries(liberafx_fixed_step_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_fixed_step_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_fixed_step_tests COMMAND liberafx_fixed_step_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/fixed-step")
    else()
        add_test(NAME liberafx_fixed_step_tests COMMAND liberafx_fixed_step_tests)
    endif()
    set_tests_properties(liberafx_fixed_step_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_fixed_step_tests)
