# Native test registration for the "vm-typed-math" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_deterministic_math_tests tests/Math/DeterministicMathTests.cpp)
target_link_libraries(liberafx_deterministic_math_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_deterministic_math_tests COMMAND liberafx_deterministic_math_tests)
add_executable(liberafx_typed_math_tests tests/Math/TypedMathTests.cpp)
target_link_libraries(liberafx_typed_math_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_typed_math_tests COMMAND liberafx_typed_math_tests)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME liberafx_vm_operations_generated
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/../Tools/Write-VmOperations.py" --check)
    add_test(NAME liberafx_vm_formulas_generated
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/../Tools/Write-VmFormulas.py" --check)
endif()
# #144 GPU math (Core/Shared/Shaders/GpuShared/LiberaMath.lsl) compiled as C++: Fast functions bit-identical to
# Core's LbFastMath, accurate functions within the stated tolerance of LbDeterministicMath. The .lsl literals get an
# f suffix first, so the C++ build evaluates in float as the shader does.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuShared/LiberaMath.lsl" LIBERAFX_MATH_LSL)
string(REGEX REPLACE "([0-9]+\\.[0-9]+(e[-+]?[0-9]+)?)([^0-9a-zA-Z_])" "\\1f\\3" LIBERAFX_MATH_LSL "${LIBERAFX_MATH_LSL}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/LiberaMath.lsl.inl" "${LIBERAFX_MATH_LSL}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuShared/LiberaMath.lsl")
add_executable(liberafx_gpu_math_parity_tests tests/Gpu/GpuMathParityTests.cpp)
target_include_directories(liberafx_gpu_math_parity_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(liberafx_gpu_math_parity_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_gpu_math_parity_tests COMMAND liberafx_gpu_math_parity_tests)
# #270 F-Curve tables: Core's lookup (Core/Source/Math/LbCurveLut.h) and the GPU's (the CurveLut section of
# GpuShared/GpuInterpreterCore.lsl, compiled as C++ the same way as LiberaMath.lsl above) give the same bits.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuShared/GpuInterpreterCore.lsl" LIBERAFX_CURVE_LUT_LSL)
string(REGEX MATCH "// BEGIN CurveLut.*// END CurveLut" LIBERAFX_CURVE_LUT_LSL "${LIBERAFX_CURVE_LUT_LSL}")
string(REGEX REPLACE "([0-9]+\\.[0-9]+(e[-+]?[0-9]+)?)([^0-9a-zA-Z_])" "\\1f\\3" LIBERAFX_CURVE_LUT_LSL "${LIBERAFX_CURVE_LUT_LSL}")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/CurveLut.lsl.inl" "${LIBERAFX_CURVE_LUT_LSL}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuShared/GpuInterpreterCore.lsl")
add_executable(liberafx_curve_lut_tests tests/Math/CurveLutTests.cpp)
target_include_directories(liberafx_curve_lut_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(liberafx_curve_lut_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_curve_lut_tests COMMAND liberafx_curve_lut_tests)
# #291 the C ABI for tools: VM operations by number (libera_vm_evaluate) and authored F-Curves (libera_curve_sample).
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_math_tests tests/Interop/InteropMathTests.cpp)
    target_link_libraries(liberafx_interop_math_tests PRIVATE liberafx_native liberafx_runtime)
    target_compile_features(liberafx_interop_math_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_math_tests COMMAND liberafx_interop_math_tests)
    # #291 the GPU interpreter's operand-only operations, compiled from the shader source into liberafx_native.
    if(LIBERAFX_GPU_REFERENCE)
        add_executable(liberafx_gpu_reference_tests tests/Gpu/GpuReferenceTests.cpp)
        target_link_libraries(liberafx_gpu_reference_tests PRIVATE liberafx_native liberafx_runtime)
        target_compile_features(liberafx_gpu_reference_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
        add_test(NAME liberafx_gpu_reference_tests COMMAND liberafx_gpu_reference_tests)
    endif()
endif()
# #395 the operations with one source (Core/Shared/Vm/Formulas.lsl) against their recorded results; with the native
# library also the shader's text.
add_executable(liberafx_formula_tests tests/Vm/FormulaTests.cpp)
target_link_libraries(liberafx_formula_tests PRIVATE liberafx_runtime)
if(LIBERAFX_BUILD_INTEROP AND LIBERAFX_GPU_REFERENCE)
    target_link_libraries(liberafx_formula_tests PRIVATE liberafx_native)
    target_compile_definitions(liberafx_formula_tests PRIVATE LIBERAFX_FORMULA_TESTS_GPU)
    target_compile_features(liberafx_formula_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
endif()
add_test(NAME liberafx_formula_tests COMMAND liberafx_formula_tests "${CMAKE_CURRENT_SOURCE_DIR}/tests/Vm/FormulaReference.txt")
