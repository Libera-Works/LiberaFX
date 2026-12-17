# Native test registration for the "runtime-host" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_effect_world_tests tests/EffectWorldTests.cpp)
target_link_libraries(liberafx_effect_world_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_effect_world_tests COMMAND liberafx_effect_world_tests)
add_executable(liberafx_spawnable_host_pool_tests tests/SpawnableHostPoolTests.cpp)
target_link_libraries(liberafx_spawnable_host_pool_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_spawnable_host_pool_tests COMMAND liberafx_spawnable_host_pool_tests)
# #289: game tags, game-tag operations, Stop with a Signal name.
add_executable(liberafx_game_tag_tests tests/GameTagTests.cpp)
target_link_libraries(liberafx_game_tag_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_game_tag_tests COMMAND liberafx_game_tag_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuPool-gameio.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuFountain-aot-100.lfxp")
else()
    add_test(NAME liberafx_game_tag_tests COMMAND liberafx_game_tag_tests)
endif()
# #153: counts what default prepared pools hold (its own counting operator new).
add_executable(liberafx_prepared_pool_memory_tests tests/PreparedPoolMemoryTests.cpp)
target_link_libraries(liberafx_prepared_pool_memory_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_prepared_pool_memory_tests
        COMMAND liberafx_prepared_pool_memory_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
endif()
add_executable(liberafx_scoped_termination_tests tests/ScopedTerminationTests.cpp)
target_link_libraries(liberafx_scoped_termination_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_scoped_termination_tests COMMAND liberafx_scoped_termination_tests)
add_executable(liberafx_instance_session_tests tests/InstanceSessionTests.cpp)
target_link_libraries(liberafx_instance_session_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_instance_session_tests COMMAND liberafx_instance_session_tests)
add_executable(liberafx_generator_pool_tests tests/GeneratorPoolTests.cpp)
target_link_libraries(liberafx_generator_pool_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_generator_pool_tests COMMAND liberafx_generator_pool_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_game_tag_tests tests/InteropGameTagTests.cpp)
    target_link_libraries(liberafx_interop_game_tag_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_game_tag_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_game_tag_tests COMMAND liberafx_interop_game_tag_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuPool-gameio.lfxp")
    endif()
    add_executable(liberafx_interop_scoped_termination_tests tests/InteropScopedTerminationTests.cpp)
    target_link_libraries(liberafx_interop_scoped_termination_tests PRIVATE liberafx_native Threads::Threads)
    target_compile_features(liberafx_interop_scoped_termination_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_scoped_termination_tests COMMAND liberafx_interop_scoped_termination_tests)
    set_tests_properties(liberafx_interop_scoped_termination_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(liberafx_interop_package_tests tests/InteropPackageTests.cpp)
    target_link_libraries(liberafx_interop_package_tests PRIVATE liberafx_native Threads::Threads)
    target_compile_features(liberafx_interop_package_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_package_cpu_tests COMMAND liberafx_interop_package_tests --cpu "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
        if(WIN32)
            add_test(NAME liberafx_interop_package_debug_tests COMMAND liberafx_interop_package_tests --debug "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/adapter")
            set_tests_properties(liberafx_interop_package_debug_tests PROPERTIES TIMEOUT 30)
        endif()
    else()
        add_test(NAME liberafx_interop_package_cpu_tests COMMAND liberafx_interop_package_tests)
        set_tests_properties(liberafx_interop_package_cpu_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
    add_executable(liberafx_interop_host_pool_tests tests/InteropHostPoolTests.cpp)
    target_link_libraries(liberafx_interop_host_pool_tests PRIVATE liberafx_native liberafx_runtime)
    add_test(NAME liberafx_interop_host_pool_tests COMMAND liberafx_interop_host_pool_tests)
endif()
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    if(LIBERAFX_BUILD_INTEROP)
        set_tests_properties(liberafx_interop_scoped_termination_tests PROPERTIES ENVIRONMENT "LIBERAFX_FORCE_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/fireworks")
        # #145: a reused pooled host equals a fresh one (wf/, cpu/ and point-set/ fixtures).
        set_tests_properties(liberafx_interop_host_pool_tests PROPERTIES ENVIRONMENT "LIBERAFX_POOL_REUSE_FIXTURE_ROOT=${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(
    liberafx_interop_host_pool_tests
    liberafx_interop_package_cpu_tests
    liberafx_interop_package_debug_tests
    liberafx_interop_scoped_termination_tests
    liberafx_prepared_pool_memory_tests
)
