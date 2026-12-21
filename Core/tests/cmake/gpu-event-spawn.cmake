# Native test registration for the "gpu-event-spawn" feature (Tools/test-features.json).
# Included by Runtime/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Runtime/tests/cmake/README.txt.
add_executable(liberafx_gpu_event_spawn_tests tests/GpuEventSpawnTests.cpp)
target_link_libraries(liberafx_gpu_event_spawn_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_gpu_event_spawn_tests COMMAND liberafx_gpu_event_spawn_tests)
