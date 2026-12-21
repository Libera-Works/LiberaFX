# Native test registration for the "morph-colors" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #102 morph colours: the Point Texture sampling rule; with fixtures (--morph-color-fixtures) the LFPA rules too.
add_executable(liberafx_morph_color_tests tests/Particles/MorphColorTests.cpp)
target_link_libraries(liberafx_morph_color_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_morph_color_tests COMMAND liberafx_morph_color_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/morph")
else()
    add_test(NAME liberafx_morph_color_tests COMMAND liberafx_morph_color_tests)
endif()
set_tests_properties(liberafx_morph_color_tests PROPERTIES SKIP_RETURN_CODE 77)
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_morph_color_tests)
