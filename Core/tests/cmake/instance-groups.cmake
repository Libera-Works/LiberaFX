# Native test registration for the "instance-groups" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
# #264: a Spawnable template's instance worlds advanced together (groups on / off, 1 / 2 / 8 lanes, fixed step, time
# scale) match bit for bit (ElementHits batch fixture). Run it by hand with --timings for the milliseconds per frame.
add_executable(liberafx_instance_group_tests tests/InstanceGroupTests.cpp)
target_link_libraries(liberafx_instance_group_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_instance_group_fixture_tests
        COMMAND liberafx_instance_group_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
endif()
liberafx_fixture_tests(liberafx_instance_group_fixture_tests)
