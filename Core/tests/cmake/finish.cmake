# Native test registration for the "finish" feature (Tools/test-features.json, #290).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_finish_tests tests/Host/FinishTests.cpp)
target_link_libraries(liberafx_finish_tests PRIVATE liberafx_block_writer liberafx_runtime)
add_test(NAME liberafx_finish_tests COMMAND liberafx_finish_tests)
# #369: what the root and its instances do over their lives, recorded (docs/design/root-as-spawnable.md §6, R0).
add_executable(liberafx_scope_record_tests tests/Host/ScopeRecordTests.cpp)
target_link_libraries(liberafx_scope_record_tests PRIVATE liberafx_runtime)
target_compile_definitions(liberafx_scope_record_tests PRIVATE
    LIBERAFX_SCOPE_RECORD_EXPECTED="${CMAKE_CURRENT_SOURCE_DIR}/tests/Host/ScopeRecord.expected.txt")
add_test(NAME liberafx_scope_record_tests COMMAND liberafx_scope_record_tests)
add_executable(liberafx_stop_tests tests/Host/StopTests.cpp)
target_link_libraries(liberafx_stop_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_stop_tests COMMAND liberafx_stop_tests)
# #135: what Core holds does not grow because an effect plays for long.
add_executable(liberafx_long_play_memory_tests tests/Host/LongPlayMemoryTests.cpp)
target_link_libraries(liberafx_long_play_memory_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_long_play_memory_tests COMMAND liberafx_long_play_memory_tests)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_long_play_samples_tests COMMAND liberafx_long_play_memory_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples")
    # Plays every sample for long: 23 s here, more than 300 s under AddressSanitizer on GitHub's two cores.
    set_tests_properties(liberafx_long_play_samples_tests PROPERTIES TIMEOUT 1200)
endif()
liberafx_fixture_tests(liberafx_long_play_samples_tests)
