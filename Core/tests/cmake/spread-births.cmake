# Native test registration for the "spread-births" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_spread_births_tests tests/Particles/SpreadBirthsTests.cpp)
    target_link_libraries(liberafx_spread_births_tests PRIVATE liberafx_native liberafx_runtime)
    target_compile_features(liberafx_spread_births_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_spread_births_tests COMMAND liberafx_spread_births_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spread-births")
    else()
        add_test(NAME liberafx_spread_births_tests COMMAND liberafx_spread_births_tests)
    endif()
    set_tests_properties(liberafx_spread_births_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_spread_births_tests)
