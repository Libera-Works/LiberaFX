# Native test registration for the "lights" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #150: lights.lfxp of --visual-check-fixtures (Tests/LightsFixture.cs).
add_executable(liberafx_lights_tests tests/Renderer/LightsTests.cpp)
target_link_libraries(liberafx_lights_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_lights_tests COMMAND liberafx_lights_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/visual-check")
endif()
liberafx_fixture_tests(liberafx_lights_tests)
