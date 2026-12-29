# Native test registration for the "many-renderers" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #420: many-renderers*.lfxp of --effect-node-fixtures (Tests/ManyRenderersFixture.cs).
add_executable(liberafx_many_renderers_tests tests/Package/ManyRenderersTests.cpp)
target_link_libraries(liberafx_many_renderers_tests PRIVATE liberafx_block_writer liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_many_renderers_tests COMMAND liberafx_many_renderers_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/effect-node")
endif()
liberafx_fixture_tests(liberafx_many_renderers_tests)
