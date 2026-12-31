# Native test registration for the "gpu-particles" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #589: for the tests that make a package's blocks themselves (Core/tests/Package/PackageBlockEncoder.h), in the other files too.
add_library(liberafx_block_writer INTERFACE)
target_compile_definitions(liberafx_block_writer INTERFACE LIBERAFX_BLOCKS_DEFINITION="${CMAKE_CURRENT_SOURCE_DIR}/../Editor/Assets/Package/Blocks.json")
target_link_libraries(liberafx_block_writer INTERFACE liberafx_runtime)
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
    target_link_libraries(liberafx_interop_gpu_payload_tests PRIVATE liberafx_block_writer liberafx_native liberafx_runtime)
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
target_link_libraries(liberafx_package_block_tests PRIVATE liberafx_block_writer liberafx_runtime)
add_test(NAME liberafx_package_block_tests COMMAND liberafx_package_block_tests)
if(Python3_Interpreter_FOUND)
    add_test(NAME liberafx_package_blocks_generated
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/../Tools/Write-PackageBlocks.py" --check)
endif()
add_executable(liberafx_gpu_payload_tests tests/Gpu/GpuPayloadTests.cpp)
target_link_libraries(liberafx_gpu_payload_tests PRIVATE liberafx_block_writer liberafx_runtime)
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
# #225 the particle kernel itself as C++, with each layout of the record. Beside what LslToCpp.cmake turns, it has numbers like
# 1e-20 and the lane .r.
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Gpu/LslToCpp.cmake")
set(LIBERAFX_GPU_RECORD_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/generated/gpu-particle-record")
foreach(shader GpuShared/LiberaMath GpuShared/Random GpuShared/VmFormulas.generated GpuShared/GradientNoise GpuShared/GpuSupport
        GpuShared/GpuLayout.generated GpuShared/GpuOperations.generated GpuShared/GpuInterpreterCore GpuParticle/GpuParticle)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/${shader}.lsl")
    liberafx_lsl_as_cpp("${source}" text)
    string(REGEX REPLACE "([^0-9a-zA-Z_.])([0-9]+e-[0-9]+)([^0-9a-zA-Z_.])" "\\1\\2f\\3" text "${text}")
    string(REGEX REPLACE "\\.r([^a-zA-Z0-9_])" ".x\\1" text "${text}")
    get_filename_component(name "${source}" NAME)
    file(WRITE "${LIBERAFX_GPU_RECORD_GENERATED}/${name}.inl" "${text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
endforeach()
add_executable(liberafx_gpu_particle_record_tests tests/Gpu/GpuParticleRecordTests.cpp)
target_include_directories(liberafx_gpu_particle_record_tests PRIVATE "${LIBERAFX_GPU_RECORD_GENERATED}")
target_link_libraries(liberafx_gpu_particle_record_tests PRIVATE liberafx_runtime)
target_compile_features(liberafx_gpu_particle_record_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
add_test(NAME liberafx_gpu_particle_record_tests COMMAND liberafx_gpu_particle_record_tests)
add_executable(liberafx_gpu_named_attribute_tests tests/Gpu/GpuNamedAttributeTests.cpp)
target_link_libraries(liberafx_gpu_named_attribute_tests PRIVATE liberafx_block_writer liberafx_runtime)
target_compile_features(liberafx_gpu_named_attribute_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
add_test(NAME liberafx_gpu_named_attribute_tests COMMAND liberafx_gpu_named_attribute_tests)
