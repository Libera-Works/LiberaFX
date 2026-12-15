# Native test registration for the "format-versions" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_spawnable_package_version_tests tests/SpawnablePackageVersionTests.cpp)
target_link_libraries(liberafx_spawnable_package_version_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_spawnable_package_version_tests COMMAND liberafx_spawnable_package_version_tests)
