# Native test registration for the "render-graph" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_render_graph_tests tests/Renderer/RenderGraphTests.cpp)
target_link_libraries(liberafx_render_graph_tests PRIVATE liberafx_block_writer liberafx_runtime Threads::Threads)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_render_graph_tests COMMAND liberafx_render_graph_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/render-graph")
else()
    add_test(NAME liberafx_render_graph_tests COMMAND liberafx_render_graph_tests)
endif()
set_tests_properties(liberafx_render_graph_tests PROPERTIES SKIP_RETURN_CODE 77)
add_executable(liberafx_render_queue_tests tests/Host/RenderQueueTests.cpp)
target_link_libraries(liberafx_render_queue_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_render_queue_tests COMMAND liberafx_render_queue_tests)
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_render_graph_tests)
