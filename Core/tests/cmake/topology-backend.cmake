# Native test registration for the "topology-backend" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_topology_compute_parity_tests tests/Topology/TopologyComputeParityTests.cpp)
target_link_libraries(liberafx_topology_compute_parity_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_topology_compute_parity_tests COMMAND liberafx_topology_compute_parity_tests)
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_topology_backend_tests tests/Interop/InteropTopologyBackendTests.cpp)
    target_link_libraries(liberafx_interop_topology_backend_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_topology_backend_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_topology_backend_tests COMMAND liberafx_interop_topology_backend_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuTopologyRibbons.lfxp")
        set_tests_properties(liberafx_interop_topology_backend_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_interop_topology_backend_tests)
