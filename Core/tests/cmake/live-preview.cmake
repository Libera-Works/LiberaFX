# Native test registration for the "live-preview" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_prepared_execution_tests tests/Host/PreparedExecutionTests.cpp)
target_link_libraries(liberafx_prepared_execution_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_prepared_execution_tests COMMAND liberafx_prepared_execution_tests)
add_executable(liberafx_live_preview_tests tests/Live/LivePreviewTests.cpp)
target_link_libraries(liberafx_live_preview_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_live_preview_tests COMMAND liberafx_live_preview_tests)
add_executable(liberafx_live_package_tests tests/Live/LivePackageTests.cpp)
target_link_libraries(liberafx_live_package_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_live_package_tests COMMAND liberafx_live_package_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/live")
else()
    add_test(NAME liberafx_live_package_tests COMMAND liberafx_live_package_tests)
endif()
set_tests_properties(liberafx_live_package_tests PROPERTIES SKIP_RETURN_CODE 77)
add_executable(liberafx_preview_invitation_tests tests/Live/PreviewInvitationTests.cpp)
target_link_libraries(liberafx_preview_invitation_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_preview_invitation_tests COMMAND liberafx_preview_invitation_tests)
# #305: the same program again with the compiler fixtures; without them it leaves those checks out.
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_live_preview_fixture_tests COMMAND liberafx_live_preview_tests)
    set_tests_properties(liberafx_live_preview_fixture_tests PROPERTIES ENVIRONMENT "LIBERAFX_INSTANCE_GAMEIO_FIXTURES=${LIBERAFX_RUNTIME_FIXTURE_ROOT}/gameio")
endif()
# #255: the same program with the compiler packages its other checks need (native-fixture-ctest).
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_prepared_execution_fixture_tests
        COMMAND liberafx_prepared_execution_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier/nested-cpu-retention.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier/nested-capture-isolation.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier-extra/same-parent-template-capture.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/hier-extra/nested-cpu-only-retention.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuMesh-static.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch/CpuMesh-animated.lfxp")
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_prepared_execution_fixture_tests liberafx_live_preview_fixture_tests liberafx_live_package_tests)
