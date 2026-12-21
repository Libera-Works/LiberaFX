# Native test registration for the "vfx-program" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_int32_tests tests/Vm/Int32RuntimeTests.cpp)
target_link_libraries(liberafx_int32_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_int32_tests COMMAND liberafx_int32_tests)
set_tests_properties(liberafx_int32_tests PROPERTIES SKIP_RETURN_CODE 77)
add_executable(liberafx_runtime_tests tests/Vm/VfxRuntimeTests.cpp)
target_link_libraries(liberafx_runtime_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_runtime_tests COMMAND liberafx_runtime_tests)
add_executable(liberafx_program_layout_validation_tests tests/Vm/ProgramLayoutValidationTests.cpp)
target_link_libraries(liberafx_program_layout_validation_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_program_layout_validation_tests COMMAND liberafx_program_layout_validation_tests)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    set_tests_properties(liberafx_int32_tests PROPERTIES ENVIRONMENT "LIBERAFX_INT32_FIXTURE_DIR=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/int32")
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_int32_tests)
