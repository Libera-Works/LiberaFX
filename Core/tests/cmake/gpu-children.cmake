# Native test registration for the "gpu-children" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_gpu_batch_tests tests/Gpu/GpuBatchTests.cpp)
target_link_libraries(liberafx_gpu_batch_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_gpu_batch_tests COMMAND liberafx_gpu_batch_tests)
add_executable(liberafx_gpu_work_tests tests/Gpu/GpuWorkTests.cpp)
target_link_libraries(liberafx_gpu_work_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_gpu_work_tests COMMAND liberafx_gpu_work_tests)
if(TARGET liberafx_native)
    add_executable(liberafx_interop_gpu_work_tests tests/Interop/InteropGpuWorkTests.cpp)
    target_link_libraries(liberafx_interop_gpu_work_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_gpu_work_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_interop_gpu_work_tests COMMAND liberafx_interop_gpu_work_tests)
endif()
