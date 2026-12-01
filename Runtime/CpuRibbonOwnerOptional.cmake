# Internal integration only. The owner is not yet a supported renderer.
target_sources(liberafx_runtime PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Core/LbCpuRibbonOwner.cpp")
target_sources(liberafx_runtime PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Core/LbCpuTopologyAttributes.cpp")
target_sources(liberafx_runtime PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Core/LbCpuTrailHistory.cpp")
target_sources(liberafx_runtime PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Core/LbCpuRibbonQueue.cpp")
target_sources(liberafx_runtime PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Core/LbCpuRibbonPlayback.cpp")
target_sources(liberafx_runtime PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Core/LbCpuRibbonCpuConsumer.cpp")
target_sources(liberafx_runtime PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Core/LbCpuRibbonEngineSession.cpp")
target_sources(liberafx_runtime PRIVATE "${CMAKE_CURRENT_LIST_DIR}/Core/LbCpuRibbonOffscreenFixture.cpp")

option(LIBERAFX_BUILD_CPU_RIBBON_EXPERIMENTAL_COMPONENTS
    "Build private CPU Ribbon engine adapter bridges (not a supported renderer)" OFF)
if(LIBERAFX_BUILD_CPU_RIBBON_EXPERIMENTAL_COMPONENTS)
    if(NOT LIBERAFX_BUILD_INTEROP)
        message(FATAL_ERROR "CPU Ribbon experimental component requires LIBERAFX_BUILD_INTEROP")
    endif()
    target_sources(liberafx_native PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/Integrations/Unity/Native/LibraCpuRibbonEngineSession.cpp")
endif()

option(LIBERAFX_BUILD_CPU_RIBBON_OFFSCREEN_FIXTURE
    "Build private Unity CPU Ribbon offscreen fixture bridge (not a supported renderer)" OFF)
if(LIBERAFX_BUILD_CPU_RIBBON_OFFSCREEN_FIXTURE)
    if(NOT LIBERAFX_BUILD_INTEROP)
        message(FATAL_ERROR "CPU Ribbon offscreen fixture requires LIBERAFX_BUILD_INTEROP")
    endif()
    target_sources(liberafx_native PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/Integrations/Unity/Native/LibraCpuRibbonOffscreenFixture.cpp")
endif()

if(LIBERAFX_BUILD_TESTS)
    add_executable(liberafx_cpu_trail_history_tests "${CMAKE_CURRENT_LIST_DIR}/tests/CpuTrailHistoryTests.cpp")
    target_link_libraries(liberafx_cpu_trail_history_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_cpu_trail_history_tests COMMAND liberafx_cpu_trail_history_tests)
    add_executable(liberafx_cpu_ribbon_owner_tests "${CMAKE_CURRENT_LIST_DIR}/tests/CpuRibbonOwnerTests.cpp")
    target_link_libraries(liberafx_cpu_ribbon_owner_tests PRIVATE liberafx_runtime)
    add_test(NAME liberafx_cpu_ribbon_owner_tests COMMAND liberafx_cpu_ribbon_owner_tests)

    add_executable(liberafx_cpu_ribbon_engine_session_tests
        "${CMAKE_CURRENT_LIST_DIR}/tests/CpuRibbonEngineSessionTests.cpp")
    target_link_libraries(liberafx_cpu_ribbon_engine_session_tests PRIVATE liberafx_runtime)
    set(LIBERAFX_CPU_RIBBON_PRIVATE_FIXTURE "" CACHE FILEPATH
        "Isolated UE private root CPU Ribbon material package; at most four live particles")
    if(LIBERAFX_CPU_RIBBON_PRIVATE_FIXTURE)
        add_test(NAME liberafx_cpu_ribbon_engine_session_tests COMMAND liberafx_cpu_ribbon_engine_session_tests
            "${LIBERAFX_CPU_RIBBON_PRIVATE_FIXTURE}")
    else()
        add_test(NAME liberafx_cpu_ribbon_engine_session_tests COMMAND liberafx_cpu_ribbon_engine_session_tests)
    endif()
    set_tests_properties(liberafx_cpu_ribbon_engine_session_tests PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(liberafx_cpu_ribbon_host_fixture_tests "${CMAKE_CURRENT_LIST_DIR}/tests/CpuRibbonHostFixtureTests.cpp")
    target_link_libraries(liberafx_cpu_ribbon_host_fixture_tests PRIVATE liberafx_runtime)
    set(LIBERAFX_CPU_RIBBON_FIXTURE "" CACHE FILEPATH
        "Compiler-produced root CPU fixture with distinct live particle positions")
    if(LIBERAFX_CPU_RIBBON_FIXTURE)
        add_test(NAME liberafx_cpu_ribbon_host_fixture_tests COMMAND liberafx_cpu_ribbon_host_fixture_tests
            "${LIBERAFX_CPU_RIBBON_FIXTURE}")
    else()
        add_test(NAME liberafx_cpu_ribbon_host_fixture_tests COMMAND liberafx_cpu_ribbon_host_fixture_tests)
    endif()
    set_tests_properties(liberafx_cpu_ribbon_host_fixture_tests PROPERTIES SKIP_RETURN_CODE 77)
    if(LIBERAFX_BUILD_CPU_RIBBON_OFFSCREEN_FIXTURE)
        add_executable(liberafx_cpu_ribbon_offscreen_fixture_interop_tests
            "${CMAKE_CURRENT_LIST_DIR}/tests/CpuRibbonOffscreenFixtureInteropTests.cpp")
        target_link_libraries(liberafx_cpu_ribbon_offscreen_fixture_interop_tests PRIVATE liberafx_native Threads::Threads)
        target_compile_features(liberafx_cpu_ribbon_offscreen_fixture_interop_tests PRIVATE cxx_std_17)
        if(LIBERAFX_CPU_RIBBON_FIXTURE)
            add_test(NAME liberafx_cpu_ribbon_offscreen_fixture_interop_tests
                COMMAND liberafx_cpu_ribbon_offscreen_fixture_interop_tests "${LIBERAFX_CPU_RIBBON_FIXTURE}")
        else()
            add_test(NAME liberafx_cpu_ribbon_offscreen_fixture_interop_tests
                COMMAND liberafx_cpu_ribbon_offscreen_fixture_interop_tests)
        endif()
        set_tests_properties(liberafx_cpu_ribbon_offscreen_fixture_interop_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
