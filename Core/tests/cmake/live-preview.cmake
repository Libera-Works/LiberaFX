# Native test registration for the "live-preview" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_prepared_execution_tests tests/Host/PreparedExecutionTests.cpp)
target_link_libraries(liberafx_prepared_execution_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_prepared_execution_tests COMMAND liberafx_prepared_execution_tests)
add_executable(liberafx_live_preview_tests tests/Live/LivePreviewTests.cpp)
target_link_libraries(liberafx_live_preview_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_live_preview_tests COMMAND liberafx_live_preview_tests)
add_executable(liberafx_preview_clock_tests tests/Live/PreviewClockTests.cpp)
target_link_libraries(liberafx_preview_clock_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_preview_clock_tests COMMAND liberafx_preview_clock_tests)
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
# #574 step 7: the live preview library, on its own.
foreach(liberafx_preview_test IN ITEMS trust discovery session)
    set(liberafx_preview_source PreviewTrustTests.cpp)
    if(liberafx_preview_test STREQUAL "discovery")
        set(liberafx_preview_source PreviewDiscoveryTests.cpp)
    elseif(liberafx_preview_test STREQUAL "session")
        set(liberafx_preview_source LivePreviewSessionTests.cpp)
    endif()
    add_executable(liberafx_preview_${liberafx_preview_test}_tests tests/Live/Preview/${liberafx_preview_source})
    target_include_directories(liberafx_preview_${liberafx_preview_test}_tests PRIVATE Source)
    target_link_libraries(liberafx_preview_${liberafx_preview_test}_tests PRIVATE liberafx_live_preview)
    add_test(NAME liberafx_preview_${liberafx_preview_test}_tests COMMAND liberafx_preview_${liberafx_preview_test}_tests)
endforeach()
if(WIN32)
    # The same program under the name of the editor, which is what the check of the program looks at.
    add_executable(liberafx_preview_editor_name_tests tests/Live/Preview/PreviewDiscoveryTests.cpp)
    target_include_directories(liberafx_preview_editor_name_tests PRIVATE Source)
    target_link_libraries(liberafx_preview_editor_name_tests PRIVATE liberafx_live_preview)
    set_target_properties(liberafx_preview_editor_name_tests PROPERTIES OUTPUT_NAME LiberaFx
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/preview-editor-name")
    add_test(NAME liberafx_preview_editor_name_tests COMMAND liberafx_preview_editor_name_tests editor)
endif()
