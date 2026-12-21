# Native test registration for the "dependency-graph" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
if(LIBERAFX_BUILD_INTEROP)
    # #203: the package's dependency table through the C ABI.
    add_executable(liberafx_package_dependency_tests tests/Package/PackageDependencyTests.cpp)
    target_link_libraries(liberafx_package_dependency_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_package_dependency_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_package_dependency_tests COMMAND liberafx_package_dependency_tests)
endif()
