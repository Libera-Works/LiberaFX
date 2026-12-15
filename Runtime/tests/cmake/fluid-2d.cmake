# Native test registration for the "fluid-2d" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_fluid2d_contract_tests tests/Fluid2DContractTests.cpp)
target_link_libraries(liberafx_fluid2d_contract_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_fluid2d_contract_tests COMMAND liberafx_fluid2d_contract_tests)
