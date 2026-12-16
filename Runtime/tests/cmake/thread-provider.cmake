# Native test registration for the "thread-provider" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_thread_provider_tests tests/ThreadProviderTests.cpp)
target_link_libraries(liberafx_thread_provider_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_thread_provider_tests COMMAND liberafx_thread_provider_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
else()
    add_test(NAME liberafx_thread_provider_tests COMMAND liberafx_thread_provider_tests)
endif()
set_tests_properties(liberafx_thread_provider_tests PROPERTIES SKIP_RETURN_CODE 77)
