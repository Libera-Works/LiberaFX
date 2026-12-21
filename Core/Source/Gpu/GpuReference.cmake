# #291: the GPU interpreter's operand-only operations compiled from the shader sources themselves into liberafx_native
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
set(LIBERAFX_GPU_REFERENCE_SHADERS LiberaMath Random GpuSupport GpuLayout.generated GpuInterpreterCore)
set(LIBERAFX_GPU_REFERENCE_GENERATED "${CMAKE_CURRENT_BINARY_DIR}/generated/gpu-reference")
foreach(shader IN LISTS LIBERAFX_GPU_REFERENCE_SHADERS)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuShared/${shader}.lsl")
    file(READ "${source}" text)
    string(REGEX REPLACE "([0-9]+\\.[0-9]+(e[-+]?[0-9]+)?)([^0-9a-zA-Z_])" "\\1f\\3" text "${text}")
    string(REGEX REPLACE "\\.([xyzw][xyzw]+)([^a-zA-Z0-9_(])" ".\\1()\\2" text "${text}")
    string(REGEX REPLACE "inout ([A-Za-z0-9_]+) " "\\1& " text "${text}")
    file(WRITE "${LIBERAFX_GPU_REFERENCE_GENERATED}/${shader}.lsl.inl" "${text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
endforeach()
target_sources(liberafx_native PRIVATE Source/Gpu/LbInteropGpuReference.cpp)
target_include_directories(liberafx_native PRIVATE "${LIBERAFX_GPU_REFERENCE_GENERATED}")
# The pragmas of LbFloatPolicy.h hold for MSVC and Clang; GCC needs the flag (Core's rule 1, #144).
if(NOT MSVC)
    set_source_files_properties(Source/Gpu/LbInteropGpuReference.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-fno-fast-math")
endif()
