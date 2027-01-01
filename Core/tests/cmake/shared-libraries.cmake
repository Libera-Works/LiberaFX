# Native test registration for the "shared-libraries" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_package_library_tests tests/Package/PackageLibraryTests.cpp)
target_link_libraries(liberafx_package_library_tests PRIVATE liberafx_block_writer liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_package_library_tests COMMAND liberafx_package_library_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/particle-sprite/cpu-sequence.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/point-set")
else()
    add_test(NAME liberafx_package_library_tests COMMAND liberafx_package_library_tests)
endif()
# #652: the damaged data of embedded libraries: a model that moves, points, the pictures of a sprite.
add_executable(liberafx_damaged_library_tests tests/Package/DamagedLibraryTests.cpp)
target_link_libraries(liberafx_damaged_library_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_damaged_library_tests COMMAND liberafx_damaged_library_tests
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/vertex-animation.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/point-set/gpu-point-set-library.lfxp"
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/particle-sprite/cpu-sequence.lfxp")
else()
    add_test(NAME liberafx_damaged_library_tests COMMAND liberafx_damaged_library_tests)
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_package_library_tests liberafx_damaged_library_tests)
