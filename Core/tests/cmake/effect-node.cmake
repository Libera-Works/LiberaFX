# Native test registration for the "effect-node" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    # #369: every renderer inside a Spawnable Group, two instances at once (--effect-node-fixtures).
    add_executable(liberafx_scope_draws_tests tests/Package/ScopeDrawsTests.cpp)
    target_link_libraries(liberafx_scope_draws_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_scope_draws_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_scope_draws_tests
            COMMAND liberafx_scope_draws_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/effect-node/scope-draws.lfxp")
    endif()
    # How groups begin and end, against the text beside the package.
    add_executable(liberafx_scope_life_tests tests/Package/ScopeLifeTests.cpp)
    target_link_libraries(liberafx_scope_life_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_scope_life_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_scope_life_tests COMMAND liberafx_scope_life_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/effect-node")
    endif()
endif()
liberafx_fixture_tests(liberafx_scope_draws_tests liberafx_scope_life_tests)
