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
endif()
# The second object that gets a host from the pool tells the game what a new host tells.
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_executable(liberafx_pooled_play_tests tests/Host/PooledPlayTests.cpp)
    target_link_libraries(liberafx_pooled_play_tests PRIVATE liberafx_block_writer liberafx_runtime)
    target_compile_definitions(liberafx_pooled_play_tests PRIVATE
        LIBERAFX_SPAWNABLE_HOST_HEADER="${CMAKE_CURRENT_SOURCE_DIR}/include/liberafx/engine/Host/LbSpawnableHost.h")
    add_test(NAME liberafx_pooled_play_tests COMMAND liberafx_pooled_play_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gameio"
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/globals" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/effect-node" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/lifecycle")
endif()
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_deliveries_fixture_tests COMMAND liberafx_deliveries_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gameio" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/globals")
    if(LIBERAFX_BUILD_INTEROP)
        set_tests_properties(liberafx_instance_game_io_tests PROPERTIES ENVIRONMENT "LIBERAFX_INSTANCE_GAMEIO_FIXTURES=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gameio")
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_instance_game_io_tests liberafx_pooled_play_tests liberafx_deliveries_fixture_tests)
