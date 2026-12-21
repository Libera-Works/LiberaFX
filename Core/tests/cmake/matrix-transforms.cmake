# Native test registration for the "matrix-transforms" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #162 units: the same effect under the Unreal (cm, Z up) and Unity (m, Y up) bases; fixtures add played effects.
add_executable(liberafx_units_basis_parity_tests tests/Math/UnitsBasisParityTests.cpp)
target_link_libraries(liberafx_units_basis_parity_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_units_basis_parity_tests
        COMMAND liberafx_units_basis_parity_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
else()
    add_test(NAME liberafx_units_basis_parity_tests COMMAND liberafx_units_basis_parity_tests)
endif()
add_executable(liberafx_solar_system_matrix_tests tests/Math/SolarSystemMatrixTests.cpp)
target_link_libraries(liberafx_solar_system_matrix_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    # #205 / #206: Compose Vector2/3 and Transform Between Points rows against a double-precision reference.
    add_test(NAME liberafx_two_point_transform_tests COMMAND liberafx_solar_system_matrix_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/two-point/program.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/two-point/checks.txt" 1e-5)
    # #230: the SolarSystem sample (Transform nodes with a Parent) against its analytic motion, and with Earth's spin changed.
    add_test(NAME liberafx_solar_system_tests COMMAND liberafx_solar_system_matrix_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/solar/program.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/solar/checks.txt" 2e-3)
    add_test(NAME liberafx_solar_system_spin_tests COMMAND liberafx_solar_system_matrix_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/solar-spin-changed/program.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/solar-spin-changed/checks.txt" 2e-3)
    add_test(NAME liberafx_matrix_rows_tests COMMAND liberafx_solar_system_matrix_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/matrix.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/solar/matrix.checks" 1e-4)
endif()
add_executable(liberafx_coordinate_time_tests tests/Host/CoordinateTimeTests.cpp)
target_link_libraries(liberafx_coordinate_time_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_coordinate_time_tests COMMAND liberafx_coordinate_time_tests)
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(
    liberafx_matrix_rows_tests
    liberafx_solar_system_spin_tests
    liberafx_solar_system_tests
    liberafx_two_point_transform_tests
    liberafx_units_basis_parity_tests
)
