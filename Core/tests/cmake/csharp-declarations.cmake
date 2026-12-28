# Native test registration for the "csharp-declarations" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
# The C++ compiler checks what Tools/Write-CSharpDeclarations.py has read in the headers. Compiling it is the test; it needs no library.
add_executable(liberafx_csharp_declarations_tests tests/Interop/CSharpDeclarationsTests.generated.cpp)
target_include_directories(liberafx_csharp_declarations_tests PRIVATE include)
target_compile_features(liberafx_csharp_declarations_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
add_test(NAME liberafx_csharp_declarations_tests COMMAND liberafx_csharp_declarations_tests)
