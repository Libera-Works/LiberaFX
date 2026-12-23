# Native test registration for the "unity-struct-sizes" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_unity_struct_sizes_tests tests/Interop/UnityStructSizesTests.cpp)
# Only the headers: it needs no library.
target_include_directories(liberafx_unity_struct_sizes_tests PRIVATE include)
target_compile_features(liberafx_unity_struct_sizes_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
target_compile_definitions(liberafx_unity_struct_sizes_tests PRIVATE
    LIBERAFX_UNITY_PLUGIN="${CMAKE_CURRENT_SOURCE_DIR}/../Plugins/Unity")
add_test(NAME liberafx_unity_struct_sizes_tests COMMAND liberafx_unity_struct_sizes_tests)
