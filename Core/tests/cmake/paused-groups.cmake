# Native test registration for the "paused-groups" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_paused_group_tests tests/Host/PausedGroupTests.cpp)
target_link_libraries(liberafx_paused_group_tests PRIVATE liberafx_runtime)
target_compile_features(liberafx_paused_group_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_paused_group_tests COMMAND liberafx_paused_group_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/spread-births")
else()
    add_test(NAME liberafx_paused_group_tests COMMAND liberafx_paused_group_tests)
endif()
set_tests_properties(liberafx_paused_group_tests PROPERTIES SKIP_RETURN_CODE 77)
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_paused_group_tests)
