# Native test registration for the "fluid-2d" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_fluid2d_contract_tests tests/Fluid2DContractTests.cpp)
target_link_libraries(liberafx_fluid2d_contract_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_fluid2d_contract_tests COMMAND liberafx_fluid2d_contract_tests)
# #305: the same program again with the compiler fixtures; without them it leaves those checks out.
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_fluid2d_contract_fixture_tests COMMAND liberafx_fluid2d_contract_tests)
    set_tests_properties(liberafx_fluid2d_contract_fixture_tests PROPERTIES ENVIRONMENT "LIBERAFX_FLUID_CONTRACT_FIXTURE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gpu-fluid/fluid-contract.bin")
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_fluid2d_contract_fixture_tests)
