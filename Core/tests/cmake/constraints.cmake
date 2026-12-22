# Native test registration for the "constraints" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# Constraint Solver CPU/GPU parity (#108): the shared GpuConstraint.lsl kernels, compiled as C++ through an HLSL shim,
# against the CPU solver on the same setup.
add_executable(liberafx_constraint_parity_tests tests/Constraints/ConstraintParityTests.cpp)
target_link_libraries(liberafx_constraint_parity_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_constraint_parity_tests COMMAND liberafx_constraint_parity_tests)
# Constrain Points (#193) on a world of its own: what readers see when the game sends new points, and a reused world.
add_executable(liberafx_constrained_points_tests tests/Constraints/ConstrainedPointsTests.cpp)
target_link_libraries(liberafx_constrained_points_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_constrained_points_tests COMMAND liberafx_constrained_points_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_constraint_tests tests/Constraints/ConstraintTests.cpp)
    target_link_libraries(liberafx_constraint_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_constraint_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_constraint_tests COMMAND liberafx_constraint_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/constraint")
    else()
        add_test(NAME liberafx_constraint_tests COMMAND liberafx_constraint_tests)
    endif()
    set_tests_properties(liberafx_constraint_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_constraint_tests)
