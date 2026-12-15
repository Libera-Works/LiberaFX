# Native test registration for the "fluid-3d" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_fluid3d_contract_tests tests/Fluid3DContractTests.cpp)
target_link_libraries(liberafx_fluid3d_contract_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_fluid3d_contract_tests COMMAND liberafx_fluid3d_contract_tests)
