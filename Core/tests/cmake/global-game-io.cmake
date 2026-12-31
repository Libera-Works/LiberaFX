# Native test registration for the "global-game-io" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_global_game_io_reentry_tests tests/Host/GlobalGameIoReentryTests.cpp) # #290: in C++, below the C ABI's lock
    target_link_libraries(liberafx_global_game_io_reentry_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_global_game_io_reentry_tests COMMAND liberafx_global_game_io_reentry_tests)
    set_tests_properties(liberafx_global_game_io_reentry_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(liberafx_global_game_io_tests tests/Host/GlobalGameIoTests.cpp tests/Host/GlobalGameIoEndTests.cpp) # #290
    target_link_libraries(liberafx_global_game_io_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_global_game_io_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_global_game_io_tests COMMAND liberafx_global_game_io_tests)
    set_tests_properties(liberafx_global_game_io_tests PROPERTIES SKIP_RETURN_CODE 77)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        set_tests_properties(liberafx_global_game_io_tests liberafx_global_game_io_reentry_tests PROPERTIES ENVIRONMENT "LIBERAFX_GLOBAL_GAMEIO_FIXTURES=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/globals")
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_global_game_io_tests liberafx_global_game_io_reentry_tests)
