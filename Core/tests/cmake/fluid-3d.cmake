# Native test registration for the "fluid-3d" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_fluid3d_contract_tests tests/Gpu/Fluid3DContractTests.cpp)
target_link_libraries(liberafx_fluid3d_contract_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_fluid3d_contract_tests COMMAND liberafx_fluid3d_contract_tests)
# #305: the same program again with the compiler fixtures; without them it leaves those checks out.
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_fluid3d_contract_fixture_tests COMMAND liberafx_fluid3d_contract_tests)
    set_tests_properties(liberafx_fluid3d_contract_fixture_tests PROPERTIES ENVIRONMENT "LIBERAFX_FLUID3D_CONTRACT_FIXTURE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/f3d/fluid3d-contract.bin")
endif()
# #349 the light grid of a lit volume: the shaders' text as C++. The pictures program is for looking, not a test.
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Gpu/Fluid3DReference.cmake")
liberafx_fluid3d_reference("${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders" "${CMAKE_CURRENT_BINARY_DIR}/generated/fluid3d-reference")
find_package(Threads REQUIRED)
foreach(name tests pictures)
    string(REPLACE "tests" "Tests" file "${name}")
    string(REPLACE "pictures" "Pictures" file "${file}")
    add_executable(liberafx_fluid3d_light_${name} tests/Gpu/Fluid3DLight${file}.cpp)
    target_include_directories(liberafx_fluid3d_light_${name} PRIVATE include "${CMAKE_CURRENT_BINARY_DIR}/generated/fluid3d-reference")
    target_link_libraries(liberafx_fluid3d_light_${name} PRIVATE Threads::Threads)
    target_compile_features(liberafx_fluid3d_light_${name} PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(NOT MSVC)
        target_compile_options(liberafx_fluid3d_light_${name} PRIVATE -ffp-contract=off -fno-fast-math)
    endif()
endforeach()
set_target_properties(liberafx_fluid3d_light_pictures PROPERTIES EXCLUDE_FROM_ALL ON)
add_test(NAME liberafx_fluid3d_light_tests COMMAND liberafx_fluid3d_light_tests)
# #399 the points that the water throws: the shader's text as C++, and Core's constants for it.
add_executable(liberafx_fluid3d_events_tests tests/Gpu/Fluid3DEventsTests.cpp)
target_include_directories(liberafx_fluid3d_events_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/fluid3d-reference")
target_link_libraries(liberafx_fluid3d_events_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_fluid3d_events_tests COMMAND liberafx_fluid3d_events_tests)
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_fluid3d_contract_fixture_tests)
