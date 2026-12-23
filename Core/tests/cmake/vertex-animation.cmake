# Native test registration for the "vertex-animation" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# The shader's own text (VertexAnimation/VertexAnimation.lsl) is compiled as C++; the two files come from
# Tools/Write-VertexAnimationData.py.
include("${CMAKE_CURRENT_SOURCE_DIR}/Source/Gpu/LslToCpp.cmake")
liberafx_lsl_to_cpp("${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/VertexAnimation/VertexAnimation.lsl"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/vertex-animation/VertexAnimation.lsl.inl")
add_executable(liberafx_vertex_animation_tests tests/Procedural/VertexAnimationTests.cpp)
target_include_directories(liberafx_vertex_animation_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/vertex-animation")
target_link_libraries(liberafx_vertex_animation_tests PRIVATE liberafx_runtime)
if(NOT MSVC)
    target_compile_options(liberafx_vertex_animation_tests PRIVATE -ffp-contract=off -fno-fast-math)
endif()
add_test(NAME liberafx_vertex_animation_tests COMMAND liberafx_vertex_animation_tests
    "${CMAKE_CURRENT_SOURCE_DIR}/../Tests/Fixtures/VertexAnimation")
