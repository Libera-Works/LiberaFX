# Native test registration for the "geometry-plan" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_geometry_plan_tests tests/GeometryPlanTests.cpp)
target_link_libraries(liberafx_geometry_plan_tests PRIVATE liberafx_geometry_plan)
add_test(NAME liberafx_geometry_plan_tests COMMAND liberafx_geometry_plan_tests)
add_executable(liberafx_geometry_plan_packet_tests tests/GeometryPlanPacketTests.cpp)
target_link_libraries(liberafx_geometry_plan_packet_tests PRIVATE liberafx_geometry_plan)
add_test(NAME liberafx_geometry_plan_packet_tests COMMAND liberafx_geometry_plan_packet_tests)
