# Native test registration for the "post-process" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_post_process_tests tests/Renderer/PostProcessTests.cpp)
target_link_libraries(liberafx_post_process_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_post_process_tests COMMAND liberafx_post_process_tests)
# #556: the places of the radial blur, and the shader's text as C++.
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Gpu/LslToCpp.cmake")
liberafx_lsl_to_cpp("${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/RadialBlur/RadialBlurMath.lsl" "${CMAKE_CURRENT_BINARY_DIR}/generated/radial-blur/RadialBlurMath.lsl.inl")
add_executable(liberafx_radial_blur_tests tests/Renderer/RadialBlurTests.cpp)
target_include_directories(liberafx_radial_blur_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/radial-blur")
target_link_libraries(liberafx_radial_blur_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_radial_blur_tests COMMAND liberafx_radial_blur_tests)
# The places of its renderer cards: radial-blur-cards*.lfxp of --post-process-fixtures (Tests/RadialBlurCardFixture.cs).
add_executable(liberafx_radial_blur_card_tests tests/Renderer/RadialBlurCardTests.cpp)
target_link_libraries(liberafx_radial_blur_card_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_radial_blur_card_tests COMMAND liberafx_radial_blur_card_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/pp")
endif()
liberafx_fixture_tests(liberafx_radial_blur_card_tests)
