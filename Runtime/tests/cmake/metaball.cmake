# Native test registration for the "metaball" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_metaball_mesher_tests tests/MetaballMesherTests.cpp)
target_link_libraries(liberafx_metaball_mesher_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_metaball_mesher_tests COMMAND liberafx_metaball_mesher_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_metaball_interop_tests tests/MetaballInteropTests.cpp)
    target_link_libraries(liberafx_metaball_interop_tests PRIVATE liberafx_native liberafx_runtime)
    target_compile_features(liberafx_metaball_interop_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_metaball_interop_tests COMMAND liberafx_metaball_interop_tests)
endif()
