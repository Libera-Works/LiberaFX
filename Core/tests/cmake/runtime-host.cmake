# Native test registration for the "runtime-host" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_effect_world_tests tests/Host/EffectWorldTests.cpp)
target_link_libraries(liberafx_effect_world_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_effect_world_tests COMMAND liberafx_effect_world_tests)
# #386: again with a CPU particle package; without one it checks only the options and the empty frame.
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_effect_world_fixture_tests
        COMMAND liberafx_effect_world_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/cpu/cpu-particles.lfxp")
endif()
add_executable(liberafx_effect_plan_tests tests/Host/EffectPlanTests.cpp)
target_link_libraries(liberafx_effect_plan_tests PRIVATE liberafx_block_writer liberafx_runtime)
add_test(NAME liberafx_effect_plan_tests COMMAND liberafx_effect_plan_tests)
# #589: the asset of an effect is loaded, and no start reads anything (its own counting operator new).
add_executable(liberafx_plan_at_load_tests tests/Host/PlanAtLoadTests.cpp)
target_link_libraries(liberafx_plan_at_load_tests PRIVATE liberafx_runtime Threads::Threads)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_plan_at_load_tests COMMAND liberafx_plan_at_load_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/cpu/cpu-particles.lfxp")
    liberafx_fixture_tests(liberafx_plan_at_load_tests)
endif()
# #579: a play that shows everything once and that nobody hears.
add_executable(liberafx_rehearsal_tests tests/Host/RehearsalTests.cpp)
target_link_libraries(liberafx_rehearsal_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_rehearsal_tests COMMAND liberafx_rehearsal_tests)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_rehearsal_sample_tests COMMAND liberafx_rehearsal_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples"
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gameio" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/globals" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/pp")
    liberafx_fixture_tests(liberafx_rehearsal_sample_tests)
endif()
add_executable(liberafx_spawnable_host_pool_tests tests/Host/SpawnableHostPoolTests.cpp)
target_link_libraries(liberafx_spawnable_host_pool_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_spawnable_host_pool_tests COMMAND liberafx_spawnable_host_pool_tests)
# #153: counts what default prepared pools hold (its own counting operator new).
add_executable(liberafx_prepared_pool_memory_tests tests/Host/PreparedPoolMemoryTests.cpp)
target_link_libraries(liberafx_prepared_pool_memory_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_prepared_pool_memory_tests
        COMMAND liberafx_prepared_pool_memory_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
endif()
add_executable(liberafx_scoped_termination_tests tests/Host/ScopedTerminationTests.cpp)
target_link_libraries(liberafx_scoped_termination_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_scoped_termination_tests COMMAND liberafx_scoped_termination_tests)
add_executable(liberafx_generator_pool_tests tests/Host/GeneratorPoolTests.cpp)
target_link_libraries(liberafx_generator_pool_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_generator_pool_tests COMMAND liberafx_generator_pool_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_scoped_termination_tests tests/Interop/InteropScopedTerminationTests.cpp)
    target_link_libraries(liberafx_interop_scoped_termination_tests PRIVATE liberafx_native liberafx_runtime Threads::Threads)
    target_compile_features(liberafx_interop_scoped_termination_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_scoped_termination_tests COMMAND liberafx_interop_scoped_termination_tests)
    set_tests_properties(liberafx_interop_scoped_termination_tests PROPERTIES SKIP_RETURN_CODE 77)
    add_executable(liberafx_interop_package_tests tests/Interop/InteropPackageTests.cpp)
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
    add_executable(liberafx_interop_host_pool_tests tests/Interop/InteropHostPoolTests.cpp)
    target_link_libraries(liberafx_interop_host_pool_tests PRIVATE liberafx_native liberafx_runtime)
    add_test(NAME liberafx_interop_host_pool_tests COMMAND liberafx_interop_host_pool_tests)
endif()
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    if(LIBERAFX_BUILD_INTEROP)
        set_tests_properties(liberafx_interop_scoped_termination_tests PROPERTIES ENVIRONMENT "LIBERAFX_FORCE_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/fireworks;LIBERAFX_ROOT_CPU_FIXTURE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/cpu/cpu-particles.lfxp;LIBERAFX_SCOPED_CPU_FIXTURE=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier-extra/nested-cpu-events.lfxp")
        # #145: a reused pooled host equals a fresh one (wf/, cpu/ and point-set/ fixtures).
        set_tests_properties(liberafx_interop_host_pool_tests PROPERTIES ENVIRONMENT "LIBERAFX_POOL_REUSE_FIXTURE_ROOT=${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
    endif()
endif()
# #305: the same program again with the compiler fixtures; without them it leaves those checks out.
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_scoped_termination_fixture_tests COMMAND liberafx_scoped_termination_tests)
    set_tests_properties(liberafx_scoped_termination_fixture_tests PROPERTIES ENVIRONMENT "LIBERAFX_LIFECYCLE_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/lifecycle")
endif()
# #255: the same program with the compiler packages its other checks need (native-fixture-ctest).
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_spawnable_host_pool_fixture_tests
        COMMAND liberafx_spawnable_host_pool_tests --hierarchy "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier/nested-cpu-retention.lfxp"
            --hierarchy "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier-extra/nested-cpu-only-retention.lfxp"
            --shared-points "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/shared-chandelier/shared-chandelier.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuFountain-aot-100.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuFountain-aot-retirement.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuPool-gameio.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/fallback/cpu-particles.lfxp")
    # #388: once an effect is as large as it gets, a frame takes no memory: Fields, Point Sets, Constraints and topologies
    # keep their lists.
    add_test(NAME liberafx_steady_frames_fixture_tests
        COMMAND liberafx_spawnable_host_pool_tests --steady "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/shared-chains/shared-chains.lfxp"
            --steady "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuConstraintCloth.lfxp"
            --steady "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuConstraintRope.lfxp"
            --steady "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuPointSetTopology.lfxp"
            --steady "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuTrailLights.lfxp"
            --steady "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/ElementHits.lfxp"
            --steady "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/FieldParentExplosion.lfxp")
    if(LIBERAFX_BUILD_INTEROP)
        add_test(NAME liberafx_interop_host_pool_fixture_tests
            COMMAND liberafx_interop_host_pool_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuFountain-aot-100.lfxp"
                "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuPool-gameio.lfxp")
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(
    liberafx_interop_host_pool_fixture_tests
    liberafx_spawnable_host_pool_fixture_tests
    liberafx_steady_frames_fixture_tests
    liberafx_effect_world_fixture_tests
    liberafx_scoped_termination_fixture_tests
    liberafx_interop_host_pool_tests
    liberafx_interop_package_cpu_tests
    liberafx_interop_package_debug_tests
    liberafx_interop_scoped_termination_tests
    liberafx_prepared_pool_memory_tests
)

# #366: each public entry (liberafx/<Feature>.h, not the engine headers) compiles alone as C99, in its own translation
# unit, so a custom engine may include only the entries it uses. Entries (and the renderer parts in liberafx/renderer/)
# are found by name: a new one is checked too.
enable_language(C)
file(GLOB liberafx_public_entries RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/include/liberafx" CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/include/liberafx/*.h" "${CMAKE_CURRENT_SOURCE_DIR}/include/liberafx/renderer/*.h")
list(FILTER liberafx_public_entries EXCLUDE REGEX "(^|/)Lb[^/]*\\.h$")
set(liberafx_public_entry_sources)
set(liberafx_public_function_count 0)
foreach(liberafx_entry IN LISTS liberafx_public_entries)
    string(REGEX REPLACE "\\.h$" "" liberafx_entry_path "${liberafx_entry}")
    string(REPLACE "/" "_" liberafx_entry_name "${liberafx_entry_path}")
    set(liberafx_entry_source "${CMAKE_CURRENT_BINARY_DIR}/public-entries/${liberafx_entry_name}.c")
    # The address of every function that the entry declares, so a function that a library lacks does not link.
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/include/liberafx/${liberafx_entry}" liberafx_entry_text)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/liberafx/${liberafx_entry}")
    string(REGEX MATCHALL "LIBERA_INTEROP_CALL[ \r\n\t]+libera_[A-Za-z0-9_]+[ \r\n\t]*\\(" liberafx_entry_functions "${liberafx_entry_text}")
    list(TRANSFORM liberafx_entry_functions REPLACE "^LIBERA_INTEROP_CALL[ \r\n\t]+(libera_[A-Za-z0-9_]+).*$" "\\1")
    if(NOT LIBERAFX_GPU_REFERENCE)
        list(REMOVE_ITEM liberafx_entry_functions libera_gpu_pure_operation) # not built without the shader sources
    endif()
    list(LENGTH liberafx_entry_functions liberafx_entry_count)
    math(EXPR liberafx_public_function_count "${liberafx_public_function_count} + ${liberafx_entry_count}")
    list(TRANSFORM liberafx_entry_functions REPLACE "^(.+)$" "    (function)\\1,\n")
    string(CONCAT liberafx_entry_table ${liberafx_entry_functions})
    file(CONFIGURE OUTPUT "${liberafx_entry_source}" CONTENT
        "#include \"liberafx/${liberafx_entry_path}.h\"\ntypedef void (*function)(void);\nstatic function volatile functions[] = {\n${liberafx_entry_table}    0};\nint liberafx_entry_${liberafx_entry_name}(void)\n{\n    int count = 0;\n    while (functions[count]) ++count;\n    return count;\n}\n")
    list(APPEND liberafx_public_entry_sources "${liberafx_entry_source}")
    string(APPEND liberafx_public_entry_calls "liberafx_entry_${liberafx_entry_name}() + ")
    string(APPEND liberafx_public_entry_declarations "int liberafx_entry_${liberafx_entry_name}(void);\n")
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/public-entries/main.c" CONTENT
    "${liberafx_public_entry_declarations}int main(void) { return ${liberafx_public_entry_calls}0 == ${liberafx_public_function_count} && ${liberafx_public_function_count} > 700 ? 0 : 1; }\n")
# #574: the program sets no definition and links the static libraries; the same source links the DLLs.
function(liberafx_public_entries_program name)
    add_executable(${name} ${liberafx_public_entry_sources} "${CMAKE_CURRENT_BINARY_DIR}/public-entries/main.c")
    target_link_libraries(${name} PRIVATE ${ARGN})
    set_target_properties(${name} PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF LINKER_LANGUAGE CXX)
    add_test(NAME ${name} COMMAND ${name})
endfunction()
liberafx_public_entries_program(liberafx_public_entries_c liberafx_static liberafx_live_preview)
if(LIBERAFX_BUILD_INTEROP)
    liberafx_public_entries_program(liberafx_public_entries_dll_c liberafx_native liberafx_live_preview_shared)
endif()
