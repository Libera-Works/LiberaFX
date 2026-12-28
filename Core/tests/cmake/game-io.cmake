# Native test registration for the "game-io" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #593: a name as a number.
add_executable(liberafx_name_id_tests tests/Math/NameIdTests.cpp)
target_link_libraries(liberafx_name_id_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_name_id_tests COMMAND liberafx_name_id_tests)
add_executable(liberafx_shared_name_tests tests/Math/SharedNameTests.cpp)
target_link_libraries(liberafx_shared_name_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_shared_name_tests COMMAND liberafx_shared_name_tests)
add_executable(liberafx_scene_binding_tests tests/Host/SceneBindingTests.cpp)
target_link_libraries(liberafx_scene_binding_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_scene_binding_tests COMMAND liberafx_scene_binding_tests)
# #369: a Signal of an owner's graph in the running instances of its groups.
add_executable(liberafx_inner_signal_tests tests/Host/InnerSignalTests.cpp)
target_link_libraries(liberafx_inner_signal_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_inner_signal_tests COMMAND liberafx_inner_signal_tests)
add_executable(liberafx_late_signal_tests tests/Host/LateSignalTests.cpp)
target_link_libraries(liberafx_late_signal_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_late_signal_tests COMMAND liberafx_late_signal_tests)
# #352: the ID of a Play, and what tells the game that it is gone, hidden or paused.
add_executable(liberafx_state_signal_tests tests/Host/StateSignalTests.cpp)
target_link_libraries(liberafx_state_signal_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_state_signal_tests COMMAND liberafx_state_signal_tests)
add_executable(liberafx_stage_tests tests/Host/StageTests.cpp) # #574
target_link_libraries(liberafx_stage_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_stage_tests COMMAND liberafx_stage_tests)
# #394: which effects have something for the game after an advance.
add_executable(liberafx_deliveries_tests tests/Host/DeliveriesTests.cpp)
target_link_libraries(liberafx_deliveries_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_deliveries_tests COMMAND liberafx_deliveries_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_instance_game_io_tests tests/Host/InstanceGameIoTests.cpp)
    target_link_libraries(liberafx_instance_game_io_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_instance_game_io_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_instance_game_io_tests COMMAND liberafx_instance_game_io_tests)
    set_tests_properties(liberafx_instance_game_io_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(liberafx_global_game_io_reentry_tests tests/Host/GlobalGameIoReentryTests.cpp) # #290: in C++, below the C ABI's lock
    target_link_libraries(liberafx_global_game_io_reentry_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_global_game_io_reentry_tests COMMAND liberafx_global_game_io_reentry_tests)
    set_tests_properties(liberafx_global_game_io_reentry_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(liberafx_global_game_io_tests tests/Host/GlobalGameIoTests.cpp tests/Host/GlobalGameIoEndTests.cpp) # #290
    target_link_libraries(liberafx_global_game_io_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_global_game_io_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_global_game_io_tests COMMAND liberafx_global_game_io_tests)
    set_tests_properties(liberafx_global_game_io_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_deliveries_fixture_tests COMMAND liberafx_deliveries_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gameio" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/globals")
    if(LIBERAFX_BUILD_INTEROP)
        set_tests_properties(liberafx_instance_game_io_tests PROPERTIES ENVIRONMENT "LIBERAFX_INSTANCE_GAMEIO_FIXTURES=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gameio")
        set_tests_properties(liberafx_global_game_io_tests liberafx_global_game_io_reentry_tests PROPERTIES ENVIRONMENT "LIBERAFX_GLOBAL_GAMEIO_FIXTURES=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/globals")
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_instance_game_io_tests liberafx_deliveries_fixture_tests liberafx_global_game_io_tests liberafx_global_game_io_reentry_tests)
