# Native test registration for the "lifecycle-signals" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_host_signal_context_tests tests/Host/HostSignalContextTests.cpp)
target_link_libraries(liberafx_host_signal_context_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_host_signal_context_tests COMMAND liberafx_host_signal_context_tests)
add_executable(liberafx_phase_primitives_tests tests/Vm/PhasePrimitivesTests.cpp)
target_link_libraries(liberafx_phase_primitives_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_phase_primitives_tests COMMAND liberafx_phase_primitives_tests)
add_executable(liberafx_lifetime_tests tests/Host/LifetimeTests.cpp)
target_link_libraries(liberafx_lifetime_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_lifetime_tests COMMAND liberafx_lifetime_tests)
add_executable(liberafx_effect_lifecycle_tests tests/Host/EffectLifecycleTests.cpp)
target_link_libraries(liberafx_effect_lifecycle_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_effect_lifecycle_tests COMMAND liberafx_effect_lifecycle_tests)
add_executable(liberafx_enum_branch_tests tests/Vm/EnumBranchTests.cpp)
target_link_libraries(liberafx_enum_branch_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_enum_branch_tests COMMAND liberafx_enum_branch_tests)
add_executable(liberafx_logical_node_tests tests/Vm/LogicalNodeTests.cpp)
target_link_libraries(liberafx_logical_node_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_logical_node_tests COMMAND liberafx_logical_node_tests)
# #305: the same program again with the compiler fixtures; without them it leaves those checks out.
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_host_signal_context_fixture_tests COMMAND liberafx_host_signal_context_tests)
    set_tests_properties(liberafx_host_signal_context_fixture_tests PROPERTIES ENVIRONMENT "LIBERAFX_QUALITY_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/quality")
endif()
# #255: the same program with the compiler packages its other checks need (native-fixture-ctest).
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_effect_lifecycle_fixture_tests
        COMMAND liberafx_effect_lifecycle_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/fireworks")
    add_test(NAME liberafx_logical_node_fixture_tests
        COMMAND liberafx_logical_node_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/logical"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/logical/logical-matrix.lfxp")
    add_test(NAME liberafx_emission_context_fixture_tests
        COMMAND liberafx_logical_node_tests --emission "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/emission")
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_effect_lifecycle_fixture_tests liberafx_logical_node_fixture_tests
    liberafx_emission_context_fixture_tests liberafx_host_signal_context_fixture_tests)
