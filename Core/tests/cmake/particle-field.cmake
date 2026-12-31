# Native test registration for the "particle-field" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_world_field_gather_tests tests/Fields/WorldFieldGatherTests.cpp)
target_link_libraries(liberafx_world_field_gather_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_world_field_gather_tests COMMAND liberafx_world_field_gather_tests)
# Read-backs with a tag: what every GPU source of a host comes back with (docs/design/foundation-2.md section 2.2).
add_executable(liberafx_readback_tests tests/Gpu/ReadbackTests.cpp)
target_link_libraries(liberafx_readback_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_readback_tests COMMAND liberafx_readback_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_readback_tests tests/Interop/InteropReadbackTests.cpp)
    target_link_libraries(liberafx_interop_readback_tests PRIVATE liberafx_native liberafx_runtime)
    target_compile_features(liberafx_interop_readback_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_readback_tests COMMAND liberafx_interop_readback_tests)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_readback_fixture_tests
            COMMAND liberafx_interop_readback_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
        set_tests_properties(liberafx_interop_readback_fixture_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
liberafx_fixture_tests(liberafx_interop_readback_fixture_tests)
