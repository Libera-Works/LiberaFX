# Native test registration for the "fluid-spray" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# #399 the points that the water throws: the shader's text as C++ (fluid-3d.cmake writes it), and Core's constants for it.
find_package(Threads REQUIRED)
add_executable(liberafx_fluid3d_events_tests tests/Gpu/Fluid3DEventsTests.cpp)
target_include_directories(liberafx_fluid3d_events_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/fluid3d-reference")
target_link_libraries(liberafx_fluid3d_events_tests PRIVATE liberafx_runtime Threads::Threads)
add_test(NAME liberafx_fluid3d_events_tests COMMAND liberafx_fluid3d_events_tests)
