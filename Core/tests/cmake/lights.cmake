# Native test registration for the "lights" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #150: lights.lfxp of --visual-check-fixtures (Tests/LightsFixture.cs).
add_executable(liberafx_lights_tests tests/Renderer/LightsTests.cpp)
target_link_libraries(liberafx_lights_tests PRIVATE liberafx_block_writer liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_lights_tests COMMAND liberafx_lights_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/visual-check")
endif()
liberafx_fixture_tests(liberafx_lights_tests)
# #349: the lights that reach a box.
add_executable(liberafx_world_lights_tests tests/Renderer/WorldLightsTests.cpp)
target_link_libraries(liberafx_world_lights_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_world_lights_tests COMMAND liberafx_world_lights_tests)
# The size of the fake lights' sum, and the shader's text as C++.
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Gpu/LslToCpp.cmake")
liberafx_lsl_to_cpp("${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/FakeLight/FakeLightMath.lsl" "${CMAKE_CURRENT_BINARY_DIR}/generated/fake-light/FakeLightMath.lsl.inl")
add_executable(liberafx_fake_light_tests tests/Renderer/FakeLightTests.cpp)
target_include_directories(liberafx_fake_light_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/fake-light")
target_link_libraries(liberafx_fake_light_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_fake_light_tests COMMAND liberafx_fake_light_tests)
# The same through the C ABI.
if(TARGET liberafx_native)
    add_executable(liberafx_interop_lights_tests tests/Interop/InteropLightsTests.cpp)
    target_link_libraries(liberafx_interop_lights_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_lights_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_lights_tests COMMAND liberafx_interop_lights_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/visual-check")
    endif()
    liberafx_fixture_tests(liberafx_interop_lights_tests)
endif()
