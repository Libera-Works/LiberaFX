# Native test registration for the "live-game" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_asset_override_tests tests/Interop/InteropAssetOverrideTests.cpp)
    target_link_libraries(liberafx_interop_asset_override_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_asset_override_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_asset_override_tests COMMAND liberafx_interop_asset_override_tests)
    # #139: the engine-less reference adapter, in C against the C ABI only (examples/MinimalAdapter).
    enable_language(C)
    add_executable(liberafx_minimal_adapter examples/MinimalAdapter/MinimalAdapter.c)
    target_link_libraries(liberafx_minimal_adapter PRIVATE liberafx_native)
    set_target_properties(liberafx_minimal_adapter PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
    if(EMSCRIPTEN)
        set_target_properties(liberafx_minimal_adapter PROPERTIES LINKER_LANGUAGE CXX) # Core is a static library there
    endif()
    add_test(NAME liberafx_minimal_adapter_usage COMMAND liberafx_minimal_adapter)
    set_tests_properties(liberafx_minimal_adapter_usage PROPERTIES WILL_FAIL ON)
    # #574: the frame of a small game with two components, in C against liberafx/Player.h.
    add_executable(liberafx_playback_adapter examples/MinimalAdapter/PlaybackAdapter.c)
    target_link_libraries(liberafx_playback_adapter PRIVATE liberafx_native)
    set_target_properties(liberafx_playback_adapter PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
    if(EMSCRIPTEN)
        set_target_properties(liberafx_playback_adapter PROPERTIES LINKER_LANGUAGE CXX)
    endif()
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        foreach(package adapter/GameIo hier/nested-cpu-retention)
            get_filename_component(name "${package}" NAME)
            add_test(NAME liberafx_playback_adapter_${name} COMMAND "${CMAKE_COMMAND}"
                -DADAPTER=$<TARGET_FILE:liberafx_playback_adapter>
                -DPACKAGE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/${package}.lfxp
                -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/expected/playback-${name}.log
                -DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/playback-adapter-${name}.log
                -P ${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/CompareLog.cmake)
        endforeach()
        foreach(package samples/CpuFountain samples/CameraSnowFollow adapter/GameIo hier/nested-cpu-retention
                samples/GpuFluidVelocity procedural/Slash)
            get_filename_component(name "${package}" NAME)
            # #255: registered whether or not the package exists, so a missing fixture fails instead of vanishing.
            add_test(NAME liberafx_minimal_adapter_${name} COMMAND "${CMAKE_COMMAND}"
                -DADAPTER=$<TARGET_FILE:liberafx_minimal_adapter>
                -DPACKAGE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/${package}.lfxp
                -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/expected/${name}.log
                -DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/minimal-adapter-${name}.log
                -P ${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/CompareLog.cmake)
        endforeach()
        # #285: a draw that reads the camera is evaluated once per camera: red for the one at x = 3, green at x = -3.
        add_test(NAME liberafx_minimal_adapter_two_cameras COMMAND liberafx_minimal_adapter --two-cameras
            ${LIBERAFX_RUNTIME_FIXTURE_ROOT}/draw-order/per-view.lfxp)
        set_tests_properties(liberafx_minimal_adapter_two_cameras PROPERTIES PASS_REGULAR_EXPRESSION
            "viewDependent=1 evaluations=2 particles=1 camera0=\\(1.00,0.00,0.00\\) camera1=\\(0.00,1.00,0.00\\)")
        # #141: a host created after the transfer plays the transferred package; one created before keeps the asset's.
        add_test(NAME liberafx_minimal_adapter_AssetOverride COMMAND "${CMAKE_COMMAND}"
            -DADAPTER=$<TARGET_FILE:liberafx_minimal_adapter>
            -DPACKAGE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuFountain.lfxp
            -DTRANSFERRED=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/adapter/GameIo.lfxp
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/expected/AssetOverride.log
            -DACTUAL=${CMAKE_CURRENT_BINARY_DIR}/minimal-adapter-AssetOverride.log
            -P ${CMAKE_CURRENT_SOURCE_DIR}/examples/MinimalAdapter/CompareLog.cmake)
    endif()
endif()
add_executable(liberafx_live_game_tests tests/Live/LiveGameTests.cpp)
target_link_libraries(liberafx_live_game_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_live_game_tests COMMAND liberafx_live_game_tests)
add_executable(liberafx_asset_override_tests tests/Host/AssetOverrideTests.cpp)
target_link_libraries(liberafx_asset_override_tests PRIVATE liberafx_runtime)
# #141: with fixtures it also lists the engine assets of compiler packages (model-draw, samples).
add_test(NAME liberafx_asset_override_tests COMMAND liberafx_asset_override_tests ${LIBERAFX_RUNTIME_FIXTURE_ROOT})
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(
    liberafx_asset_override_tests
    liberafx_minimal_adapter_AssetOverride
    liberafx_minimal_adapter_CpuFountain
    liberafx_minimal_adapter_CameraSnowFollow
    liberafx_minimal_adapter_GameIo
    liberafx_minimal_adapter_nested-cpu-retention
    liberafx_minimal_adapter_GpuFluidVelocity
    liberafx_minimal_adapter_Slash
    liberafx_minimal_adapter_two_cameras
    liberafx_playback_adapter_GameIo
    liberafx_playback_adapter_nested-cpu-retention
)
