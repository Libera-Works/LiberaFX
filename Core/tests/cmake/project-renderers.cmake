# Native test registration for the "project-renderers" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #302: project-renderer.lfxp of --visual-check-fixtures (Tests/ProjectRendererFixture.cs).
add_executable(liberafx_renderer_frame_tests tests/Renderer/RendererFrameTests.cpp)
target_link_libraries(liberafx_renderer_frame_tests PRIVATE liberafx_block_writer liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_renderer_frame_tests
        COMMAND liberafx_renderer_frame_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/visual-check")
endif()
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_renderers_tests tests/Interop/InteropRenderersTests.cpp)
    target_link_libraries(liberafx_interop_renderers_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_renderers_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_renderers_tests
            COMMAND liberafx_interop_renderers_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/visual-check")
    endif()
endif()
liberafx_fixture_tests(liberafx_renderer_frame_tests liberafx_interop_renderers_tests)
