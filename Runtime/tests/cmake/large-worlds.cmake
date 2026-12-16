# Native test registration for the "large-worlds" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    # #144 stage 5: exact ticks, instance origin O (far-origin equality), World Position, World Field origin F.
    add_executable(liberafx_large_world_tests tests/LargeWorldTests.cpp)
    target_link_libraries(liberafx_large_world_tests PRIVATE liberafx_native liberafx_runtime)
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_large_world_tests COMMAND liberafx_large_world_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}")
    else()
        add_test(NAME liberafx_large_world_tests COMMAND liberafx_large_world_tests)
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_large_world_tests)
