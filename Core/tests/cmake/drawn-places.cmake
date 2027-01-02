# Native test registration for the "drawn-places" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_drawn_places_tests tests/Renderer/DrawnPlacesTests.cpp)
target_link_libraries(liberafx_drawn_places_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_drawn_places_tests COMMAND liberafx_drawn_places_tests)
if(TARGET liberafx_native)
    add_executable(liberafx_gpu_model_places_tests tests/Gpu/GpuModelPlacesTests.cpp)
    target_link_libraries(liberafx_gpu_model_places_tests PRIVATE liberafx_native liberafx_runtime)
    target_compile_features(liberafx_gpu_model_places_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    add_test(NAME liberafx_gpu_model_places_tests COMMAND liberafx_gpu_model_places_tests)
endif()
