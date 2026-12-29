# Native test registration for the "game-tags" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #289: game tags, game-tag operations, Stop with a Signal name (Core and the C ABI). Both read compiler fixtures.
add_executable(liberafx_game_tag_tests tests/Host/GameTagTests.cpp)
target_link_libraries(liberafx_game_tag_tests PRIVATE liberafx_block_writer liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_game_tag_tests COMMAND liberafx_game_tag_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuPool-gameio.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuFountain-aot-100.lfxp")
endif()
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_game_tag_tests tests/Interop/InteropGameTagTests.cpp)
    target_link_libraries(liberafx_interop_game_tag_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_game_tag_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_game_tag_tests COMMAND liberafx_interop_game_tag_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuPool-gameio.lfxp")
    endif()
endif()
liberafx_fixture_tests(
    liberafx_game_tag_tests
    liberafx_interop_game_tag_tests
)
