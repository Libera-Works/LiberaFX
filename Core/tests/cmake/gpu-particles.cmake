# Native test registration for the "gpu-particles" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_gpu_contract_parity_tests tests/Gpu/GpuContractParityTests.cpp)
target_link_libraries(liberafx_gpu_contract_parity_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_gpu_contract_parity_tests COMMAND liberafx_gpu_contract_parity_tests)
# #291: the generated declarations of the GPU particle record are up to date and product code has no copy of its own.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME liberafx_gpu_layout_generated
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/../Tools/Write-GpuLayout.py" --check)
endif()
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_gpu_payload_tests tests/Interop/InteropGpuPayloadTests.cpp)
    target_link_libraries(liberafx_interop_gpu_payload_tests PRIVATE liberafx_native liberafx_runtime)
    target_compile_definitions(liberafx_interop_gpu_payload_tests PRIVATE LIBERAFX_BLOCKS_DEFINITION="${CMAKE_CURRENT_SOURCE_DIR}/../Editor/Assets/Package/Blocks.json")
    target_compile_features(liberafx_interop_gpu_payload_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_gpu_payload_tests COMMAND liberafx_interop_gpu_payload_tests)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_gpu_payload_fixture_tests
            COMMAND liberafx_interop_gpu_payload_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
        set_tests_properties(liberafx_interop_gpu_payload_fixture_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
# #589: the binary blocks of a package, and that the generated declarations are up to date.
add_executable(liberafx_package_block_tests tests/Package/PackageBlockTests.cpp)
target_link_libraries(liberafx_package_block_tests PRIVATE liberafx_runtime)
target_compile_definitions(liberafx_package_block_tests PRIVATE LIBERAFX_BLOCKS_DEFINITION="${CMAKE_CURRENT_SOURCE_DIR}/../Editor/Assets/Package/Blocks.json")
add_test(NAME liberafx_package_block_tests COMMAND liberafx_package_block_tests)
if(Python3_Interpreter_FOUND)
    add_test(NAME liberafx_package_blocks_generated
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/../Tools/Write-PackageBlocks.py" --check)
endif()
add_executable(liberafx_gpu_payload_tests tests/Gpu/GpuPayloadTests.cpp)
target_link_libraries(liberafx_gpu_payload_tests PRIVATE liberafx_runtime)
target_compile_definitions(liberafx_gpu_payload_tests PRIVATE LIBERAFX_BLOCKS_DEFINITION="${CMAKE_CURRENT_SOURCE_DIR}/../Editor/Assets/Package/Blocks.json")
add_test(NAME liberafx_gpu_payload_tests COMMAND liberafx_gpu_payload_tests)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_gpu_payload_fixture_tests
        COMMAND liberafx_gpu_payload_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
    set_tests_properties(liberafx_gpu_payload_fixture_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
# #328: a game's program with the C++ version of a pack's operator compiled in, as LIBERAFX_PROJECT_NODE_SOURCES does for a plugin.
add_executable(liberafx_pack_operator_node_tests tests/Host/PackOperatorNodeTests.cpp tests/Host/PackOperator/StudioStep.cpp)
target_compile_definitions(liberafx_pack_operator_node_tests PRIVATE LIBERAFX_HAS_PROJECT_NODES=1)
target_link_libraries(liberafx_pack_operator_node_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_pack_operator_node_tests COMMAND liberafx_pack_operator_node_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/project-shader/cpu")
else()
    add_test(NAME liberafx_pack_operator_node_tests COMMAND liberafx_pack_operator_node_tests)
endif()
set_tests_properties(liberafx_pack_operator_node_tests PROPERTIES SKIP_RETURN_CODE 77)
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_gpu_payload_fixture_tests liberafx_interop_gpu_payload_fixture_tests
    liberafx_pack_operator_node_tests)
