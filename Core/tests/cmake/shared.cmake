# Native test registration for the "shared" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_draw_description_fixture_tests
            COMMAND liberafx_interop_draw_description_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
    endif()
    add_executable(liberafx_interop_frame_inputs_tests tests/Interop/InteropFrameInputsTests.cpp)
    target_link_libraries(liberafx_interop_frame_inputs_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_frame_inputs_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_frame_inputs_tests COMMAND liberafx_interop_frame_inputs_tests)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_frame_inputs_fixture_tests COMMAND liberafx_interop_frame_inputs_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CameraSnowFollow.lfxp")
    endif()
    add_executable(liberafx_interop_custom_nodes_tests tests/Interop/InteropCustomNodesTests.cpp)
    target_link_libraries(liberafx_interop_custom_nodes_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_custom_nodes_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_custom_nodes_tests COMMAND liberafx_interop_custom_nodes_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp")
    else()
        add_test(NAME liberafx_interop_custom_nodes_tests COMMAND liberafx_interop_custom_nodes_tests)
    endif()
    add_executable(liberafx_interop_playback_tests tests/Interop/InteropPlaybackTests.cpp)
    target_link_libraries(liberafx_interop_playback_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_playback_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_playback_tests COMMAND liberafx_interop_playback_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp")
        set_tests_properties(liberafx_interop_playback_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    add_executable(liberafx_interop_fluid_tests tests/Interop/InteropFluidTests.cpp)
    target_link_libraries(liberafx_interop_fluid_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_fluid_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_fluid_tests COMMAND liberafx_interop_fluid_tests)
    add_executable(liberafx_interop_hooks_tests tests/Interop/InteropHooksTests.cpp)
    target_link_libraries(liberafx_interop_hooks_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_hooks_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_hooks_tests COMMAND liberafx_interop_hooks_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp")
    else()
        add_test(NAME liberafx_interop_hooks_tests COMMAND liberafx_interop_hooks_tests)
    endif()
    add_executable(liberafx_interop_preview_tests tests/Interop/InteropPreviewTests.cpp)
    target_link_libraries(liberafx_interop_preview_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_preview_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_preview_tests COMMAND liberafx_interop_preview_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/live/Live.before.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/live/Live.unsupported.lfxp")
    else()
        add_test(NAME liberafx_interop_preview_tests COMMAND liberafx_interop_preview_tests)
    endif()
    add_executable(liberafx_interop_live_game_tests tests/Interop/InteropLiveGameTests.cpp)
    target_link_libraries(liberafx_interop_live_game_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_live_game_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_live_game_tests COMMAND liberafx_interop_live_game_tests)
    add_executable(liberafx_interop_package_info_tests tests/Interop/InteropPackageInfoTests.cpp)
    target_link_libraries(liberafx_interop_package_info_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_package_info_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_package_info_tests COMMAND liberafx_interop_package_info_tests)
endif()
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_draw_description_fixture_tests
        COMMAND liberafx_draw_description_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
endif()
add_executable(liberafx_frame_inputs_tests tests/Host/FrameInputsTests.cpp)
target_link_libraries(liberafx_frame_inputs_tests PRIVATE liberafx_runtime)
target_compile_definitions(liberafx_frame_inputs_tests PRIVATE
    LIBERAFX_FRAME_INPUTS_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/tests/Host/FrameInputs.expected.txt")
add_test(NAME liberafx_frame_inputs_tests COMMAND liberafx_frame_inputs_tests)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_frame_inputs_fixture_tests
        COMMAND liberafx_frame_inputs_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CameraSnowFollow.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp")
endif()
add_executable(liberafx_json_tests tests/Package/JsonTests.cpp)
target_link_libraries(liberafx_json_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_json_tests COMMAND liberafx_json_tests)
add_executable(liberafx_spawnable_package_tests tests/Package/SpawnablePackageTests.cpp)
target_link_libraries(liberafx_spawnable_package_tests PRIVATE liberafx_runtime)
add_executable(liberafx_spawnable_host_tests tests/Host/SpawnableHostTests.cpp)
target_link_libraries(liberafx_spawnable_host_tests PRIVATE liberafx_runtime)
add_executable(liberafx_nested_spawnable_tests tests/Host/NestedSpawnableTests.cpp)
target_link_libraries(liberafx_nested_spawnable_tests PRIVATE liberafx_runtime)
# #255: these three do nothing without compiler packages, and nothing ran the first two.
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_spawnable_package_fixture_tests
        COMMAND liberafx_spawnable_package_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spawnable/spawnable.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spawnable/spawnable.metadata.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spawnable/spawnable.legacy.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spawnable/spawnable.legacy-tail.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spawnable/spawnable.gpu-programs.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spawnable/spawnable.template-gameio.lfxp")
    add_test(NAME liberafx_spawnable_host_fixture_tests
        COMMAND liberafx_spawnable_host_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/fireworks")
    add_test(NAME liberafx_nested_spawnable_fixture_tests
        COMMAND liberafx_nested_spawnable_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier/nested-cpu-retention.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier/nested-capture-isolation.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier-extra/same-parent-template-capture.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier-extra/nested-cpu-only-retention.lfxp")
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(
    liberafx_nested_spawnable_fixture_tests
    liberafx_spawnable_host_fixture_tests
    liberafx_spawnable_package_fixture_tests
    liberafx_draw_description_fixture_tests
    liberafx_frame_inputs_fixture_tests
    liberafx_interop_custom_nodes_tests
    liberafx_interop_draw_description_fixture_tests
    liberafx_interop_frame_inputs_fixture_tests
    liberafx_interop_hooks_tests
    liberafx_interop_playback_tests
    liberafx_interop_preview_tests
)
