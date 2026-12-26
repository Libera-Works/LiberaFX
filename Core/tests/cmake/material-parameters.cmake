# Native test registration for the "material-parameters" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_material_parameter_constants_tests tests/Renderer/MaterialParameterConstantsTests.cpp)
target_link_libraries(liberafx_material_parameter_constants_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_material_parameter_constants_tests COMMAND liberafx_material_parameter_constants_tests)
