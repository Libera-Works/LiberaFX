# Native test registration for the "game-api" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #290: options, states, properties and time of one effect through the C ABI. Reads compiler fixtures.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_game_api_tests tests/Interop/InteropGameApiTests.cpp)
    target_link_libraries(liberafx_interop_game_api_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_game_api_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_game_api_tests COMMAND liberafx_interop_game_api_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
    set_tests_properties(liberafx_interop_game_api_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
liberafx_fixture_tests(liberafx_interop_game_api_tests)
add_executable(liberafx_stage_tests tests/Host/StageTests.cpp) # #574
target_link_libraries(liberafx_stage_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_stage_tests COMMAND liberafx_stage_tests)
add_executable(liberafx_game_call_tests tests/Host/GameCallTests.cpp) # #647
target_link_libraries(liberafx_game_call_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_game_call_tests COMMAND liberafx_game_call_tests)
