# Native test registration for the "game-io" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_scene_binding_tests tests/Host/SceneBindingTests.cpp)
target_link_libraries(liberafx_scene_binding_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_scene_binding_tests COMMAND liberafx_scene_binding_tests)
# #369: a Signal of an owner's graph in the running instances of its groups.
add_executable(liberafx_inner_signal_tests tests/Host/InnerSignalTests.cpp)
target_link_libraries(liberafx_inner_signal_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_inner_signal_tests COMMAND liberafx_inner_signal_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_instance_game_io_tests tests/Host/InstanceGameIoTests.cpp)
    target_link_libraries(liberafx_instance_game_io_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_instance_game_io_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_instance_game_io_tests COMMAND liberafx_instance_game_io_tests)
    set_tests_properties(liberafx_instance_game_io_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    if(LIBERAFX_BUILD_INTEROP)
        set_tests_properties(liberafx_instance_game_io_tests PROPERTIES ENVIRONMENT "LIBERAFX_INSTANCE_GAMEIO_FIXTURES=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gameio")
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_instance_game_io_tests)
