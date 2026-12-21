# Native test registration for the "thread-provider" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# Without arguments the test plays built-in effects; with the batch fixtures it plays CpuFountain-N and checks their
# compiled cost weights (#251 §6b), registered separately with the fixture label (#255).
add_executable(liberafx_thread_provider_tests tests/Host/ThreadProviderTests.cpp)
target_link_libraries(liberafx_thread_provider_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_thread_provider_tests COMMAND liberafx_thread_provider_tests)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_thread_provider_fixture_tests
        COMMAND liberafx_thread_provider_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
endif()
liberafx_fixture_tests(liberafx_thread_provider_fixture_tests)
# #259: Core starts no thread of its own (a source check).
add_test(NAME liberafx_no_core_threads
    COMMAND "${CMAKE_COMMAND}" "-DCORE=${CMAKE_CURRENT_SOURCE_DIR}/Source" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/Host/NoCoreThreads.cmake")
