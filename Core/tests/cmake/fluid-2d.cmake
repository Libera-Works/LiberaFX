# Native test registration for the "fluid-2d" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_fluid2d_contract_tests tests/Gpu/Fluid2DContractTests.cpp)
target_link_libraries(liberafx_fluid2d_contract_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_fluid2d_contract_tests COMMAND liberafx_fluid2d_contract_tests)
# #305: the same program again with the compiler fixtures; without them it leaves those checks out.
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_fluid2d_contract_fixture_tests COMMAND liberafx_fluid2d_contract_tests)
    set_tests_properties(liberafx_fluid2d_contract_fixture_tests PROPERTIES ENVIRONMENT "LIBERAFX_FLUID_CONTRACT_FIXTURE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gpu-fluid/fluid-contract.bin")
endif()
# #498 side-view water: the shader's text as C++, run by Core's plan.
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Gpu/Fluid2DReference.cmake")
liberafx_fluid2d_reference("${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders" "${CMAKE_CURRENT_BINARY_DIR}/generated/fluid2d-reference")
find_package(Threads REQUIRED)
add_executable(liberafx_fluid2d_water_tests tests/Gpu/Fluid2DWaterTests.cpp)
target_include_directories(liberafx_fluid2d_water_tests PRIVATE include "${CMAKE_CURRENT_BINARY_DIR}/generated/fluid2d-reference")
target_link_libraries(liberafx_fluid2d_water_tests PRIVATE Threads::Threads)
target_compile_features(liberafx_fluid2d_water_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
if(NOT MSVC)
    target_compile_options(liberafx_fluid2d_water_tests PRIVATE -ffp-contract=off -fno-fast-math)
endif()
add_test(NAME liberafx_fluid2d_water_tests COMMAND liberafx_fluid2d_water_tests)
# #565 the source: its speed, and what only pours or pushes.
add_executable(liberafx_fluid2d_source_tests tests/Gpu/Fluid2DSourceTests.cpp)
target_include_directories(liberafx_fluid2d_source_tests PRIVATE include "${CMAKE_CURRENT_BINARY_DIR}/generated/fluid2d-reference")
target_link_libraries(liberafx_fluid2d_source_tests PRIVATE Threads::Threads)
target_compile_features(liberafx_fluid2d_source_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
if(NOT MSVC)
    target_compile_options(liberafx_fluid2d_source_tests PRIVATE -ffp-contract=off -fno-fast-math)
endif()
add_test(NAME liberafx_fluid2d_source_tests COMMAND liberafx_fluid2d_source_tests)
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_fluid2d_contract_fixture_tests)

add_executable(liberafx_gpu_work_fluid2d_tests tests/Gpu/GpuWorkFluid2DTests.cpp)
target_link_libraries(liberafx_gpu_work_fluid2d_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_gpu_work_fluid2d_tests COMMAND liberafx_gpu_work_fluid2d_tests)
