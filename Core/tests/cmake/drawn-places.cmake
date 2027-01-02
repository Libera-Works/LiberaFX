# Native test registration for the "drawn-places" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_drawn_places_tests tests/Renderer/DrawnPlacesTests.cpp)
target_link_libraries(liberafx_drawn_places_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_drawn_places_tests COMMAND liberafx_drawn_places_tests)
