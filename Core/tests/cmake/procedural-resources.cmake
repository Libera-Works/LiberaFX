# Native test registration for the "procedural-resources" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_procedural_tests tests/Procedural/ProceduralResourceTests.cpp)
target_link_libraries(liberafx_procedural_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_procedural_tests COMMAND liberafx_procedural_tests)
# #356 the pixel program: its packet with the fixture, and every operation. The CPU runs the shader's text, so the checked-in
# C++ of it must be the one of the present .lsl files.
foreach(name packet operation)
    string(REPLACE "packet" "Packet" file "${name}")
    string(REPLACE "operation" "Operation" file "${file}")
    add_executable(liberafx_pixel_program_${name}_tests tests/Procedural/PixelProgram${file}Tests.cpp)
    target_link_libraries(liberafx_pixel_program_${name}_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_pixel_program_${name}_tests COMMAND liberafx_pixel_program_${name}_tests)
endforeach()
# The steps of a Repeat against the interpreter, bit by bit.
add_executable(liberafx_pixel_repeat_tests tests/Procedural/PixelRepeatTests.cpp)
target_link_libraries(liberafx_pixel_repeat_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_pixel_repeat_tests COMMAND liberafx_pixel_repeat_tests)
add_test(NAME liberafx_pixel_shader_current
    COMMAND "${CMAKE_COMMAND}" -DCHECK=1 -P "${CMAKE_CURRENT_SOURCE_DIR}/Source/Procedural/PixelShaderCpp.cmake")
# #357, #348 the noises and tiles of the image nodes (Procedural/PixelNoise.lsl, PixelTiles.lsl), compiled as C++ from the shader source.
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Gpu/LslToCpp.cmake")
foreach(shader GpuShared/LiberaMath GpuShared/Random Procedural/PixelNoise Procedural/PixelTiles)
    get_filename_component(name "${shader}" NAME)
    liberafx_lsl_to_cpp("${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/${shader}.lsl"
        "${CMAKE_CURRENT_BINARY_DIR}/generated/pixel-noise/${name}.lsl.inl")
endforeach()
foreach(name noise tile)
    string(REPLACE "noise" "Noise" file "${name}")
    string(REPLACE "tile" "Tile" file "${file}")
    add_executable(liberafx_pixel_${name}_tests tests/Procedural/Pixel${file}Tests.cpp)
    target_include_directories(liberafx_pixel_${name}_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/pixel-noise")
    target_compile_features(liberafx_pixel_${name}_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(NOT MSVC)
        target_compile_options(liberafx_pixel_${name}_tests PRIVATE -ffp-contract=off -fno-fast-math)
    endif()
    add_test(NAME liberafx_pixel_${name}_tests COMMAND liberafx_pixel_${name}_tests)
endforeach()
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_adapters_tests tests/Interop/InteropAdaptersTests.cpp)
    target_link_libraries(liberafx_interop_adapters_tests PRIVATE liberafx_block_writer liberafx_native)
    target_compile_features(liberafx_interop_adapters_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_adapters_tests COMMAND liberafx_interop_adapters_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuRibbonFaceCamera.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/Beam.lfdr"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/SplinePetals.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/GpuSplinePetals.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/draw-order/per-view-ribbon.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/draw-order/per-view-chain-ribbon.lfxp")
        set_tests_properties(liberafx_interop_adapters_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_interop_adapters_tests)
