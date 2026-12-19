# Native test registration for the "execution-debugger" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_execution_debugger_runtime_tests tests/ExecutionDebuggerRuntimeTests.cpp)
target_link_libraries(liberafx_execution_debugger_runtime_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_execution_debugger_runtime_tests COMMAND liberafx_execution_debugger_runtime_tests)
set_tests_properties(liberafx_execution_debugger_runtime_tests PROPERTIES SKIP_RETURN_CODE 77)
add_executable(liberafx_execution_debugger_tests tests/ExecutionDebuggerTests.cpp)
target_link_libraries(liberafx_execution_debugger_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_execution_debugger_tests COMMAND liberafx_execution_debugger_tests)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    set_tests_properties(liberafx_execution_debugger_runtime_tests PROPERTIES ENVIRONMENT
        "LIBERAFX_INT32_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/int32;LIBERAFX_DEBUG_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/debugger;LIBERAFX_DEBUG_BRANCH_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/enum-branch;LIBERAFX_DEBUG_QUALITY_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/quality;LIBERAFX_DEBUG_PHASE_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/lifecycle")
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_execution_debugger_runtime_tests)
