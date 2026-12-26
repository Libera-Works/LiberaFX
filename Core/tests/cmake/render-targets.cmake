# Native test registration for the "render-targets" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_render_target_slot_tests tests/Renderer/RenderTargetSlotTests.cpp)
    target_link_libraries(liberafx_render_target_slot_tests PRIVATE liberafx_runtime liberafx_native)
    target_compile_definitions(liberafx_render_target_slot_tests PRIVATE
        LIBERAFX_RENDER_TARGET_SLOT_CASES="${CMAKE_CURRENT_SOURCE_DIR}/tests/Renderer/RenderTargetSlotCases.json")
    add_test(NAME liberafx_render_target_slot_tests COMMAND liberafx_render_target_slot_tests)
endif()
