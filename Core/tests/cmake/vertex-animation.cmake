# Native test registration for the "vertex-animation" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# The test runs the shader's own text (LbVertexAnimationShader.generated.inl, checked by the last test here); the
# two files come from Tools/Write-VertexAnimationData.py.
add_executable(liberafx_vertex_animation_tests tests/Procedural/VertexAnimationTests.cpp)
target_link_libraries(liberafx_vertex_animation_tests PRIVATE liberafx_runtime)
if(NOT MSVC)
    target_compile_options(liberafx_vertex_animation_tests PRIVATE -ffp-contract=off -fno-fast-math)
endif()
add_test(NAME liberafx_vertex_animation_tests COMMAND liberafx_vertex_animation_tests
    "${CMAKE_CURRENT_SOURCE_DIR}/../Tests/Fixtures/VertexAnimation")
add_test(NAME liberafx_vertex_animation_shader_current
    COMMAND "${CMAKE_COMMAND}" -DCHECK=1 -P "${CMAKE_CURRENT_SOURCE_DIR}/Source/Procedural/VertexAnimationCpp.cmake")
