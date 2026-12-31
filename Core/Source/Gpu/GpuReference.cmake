# #291: the GPU interpreter's operand-only operations compiled from the shader sources themselves into the libraries
# with the C interface, the targets in LIBERAFX_GPU_REFERENCE_TARGETS
# (libera_gpu_pure_operation, LbInteropGpuReference.cpp): the values the converter's tests and the engine GPU references
# expect, with no hand-written copy of the shader maths. The shader text becomes C++ at configure time (see LbLslCpp.h):
# float literals get an f suffix, a swizzle .xyz becomes the call .xyz(), and `inout T name` becomes `T& name`.
# A tools-only function: an exported engine SDK holds no .lsl sources (its shaders are generated), so it builds Core
# without it and LIBERAFX_GPU_REFERENCE stays OFF.
set(LIBERAFX_GPU_REFERENCE OFF)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuShared/GpuInterpreterCore.lsl")
    return()
endif()
set(LIBERAFX_GPU_REFERENCE ON)
include("${CMAKE_CURRENT_LIST_DIR}/LslToCpp.cmake")
set(LIBERAFX_GPU_REFERENCE_SHADERS LiberaMath Random VmFormulas.generated GradientNoise GpuSupport GpuLayout.generated GpuOperations.generated GpuInterpreterCore)
set(LIBERAFX_GPU_REFERENCE_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/generated/gpu-reference")
foreach(shader IN LISTS LIBERAFX_GPU_REFERENCE_SHADERS)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuShared/${shader}.lsl")
    liberafx_lsl_to_cpp("${source}" "${LIBERAFX_GPU_REFERENCE_GENERATED}/${shader}.lsl.inl")
endforeach()
foreach(target IN LISTS LIBERAFX_GPU_REFERENCE_TARGETS)
    target_sources(${target} PRIVATE Source/Gpu/LbInteropGpuReference.cpp)
    target_include_directories(${target} PRIVATE "${LIBERAFX_GPU_REFERENCE_GENERATED}")
endforeach()
# The pragmas of LbFloatPolicy.h hold for MSVC and Clang; GCC needs the flag (Core's rule 1, #144).
if(NOT MSVC)
    set_source_files_properties(Source/Gpu/LbInteropGpuReference.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-fno-fast-math")
endif()
