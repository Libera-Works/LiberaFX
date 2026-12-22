# Native test registration for the "procedural-resources" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_procedural_tests tests/Procedural/ProceduralResourceTests.cpp)
target_link_libraries(liberafx_procedural_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_procedural_tests COMMAND liberafx_procedural_tests)
# #356 the row form of a pixel program and its fixture packet.
add_executable(liberafx_pixel_program_packet_tests tests/Procedural/PixelProgramPacketTests.cpp)
target_include_directories(liberafx_pixel_program_packet_tests PRIVATE include)
target_compile_features(liberafx_pixel_program_packet_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
add_test(NAME liberafx_pixel_program_packet_tests COMMAND liberafx_pixel_program_packet_tests)
# #357 the noises of the image nodes (Procedural/PixelNoise.lsl), compiled as C++ from the shader source.
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Gpu/LslToCpp.cmake")
foreach(shader GpuShared/LiberaMath Procedural/PixelNoise)
    get_filename_component(name "${shader}" NAME)
    liberafx_lsl_to_cpp("${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/${shader}.lsl"
        "${CMAKE_CURRENT_BINARY_DIR}/generated/pixel-noise/${name}.lsl.inl")
endforeach()
add_executable(liberafx_pixel_noise_tests tests/Procedural/PixelNoiseTests.cpp)
target_include_directories(liberafx_pixel_noise_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/pixel-noise")
target_compile_features(liberafx_pixel_noise_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
if(NOT MSVC)
    target_compile_options(liberafx_pixel_noise_tests PRIVATE -ffp-contract=off -fno-fast-math)
endif()
add_test(NAME liberafx_pixel_noise_tests COMMAND liberafx_pixel_noise_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_adapters_tests tests/Interop/InteropAdaptersTests.cpp)
    target_link_libraries(liberafx_interop_adapters_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_adapters_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_adapters_tests COMMAND liberafx_interop_adapters_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuRibbonFaceCamera.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/Beam.render.json"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/SplinePetals.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/GpuSplinePetals.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/draw-order/per-view-ribbon.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/draw-order/per-view-chain-ribbon.lfxp")
        set_tests_properties(liberafx_interop_adapters_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_interop_adapters_tests)
