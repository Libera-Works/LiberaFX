# Native test registration for the "topology-backend" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_topology_compute_parity_tests tests/Topology/TopologyComputeParityTests.cpp)
target_link_libraries(liberafx_topology_compute_parity_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_topology_compute_parity_tests COMMAND liberafx_topology_compute_parity_tests)
add_executable(liberafx_topology_order_tests tests/Topology/TopologyOrderTests.cpp)
target_link_libraries(liberafx_topology_order_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_topology_order_tests COMMAND liberafx_topology_order_tests)
# #634: GpuTopologyCustom.lsl without its interpreter: the ranks, and the strips from the links that a rule graph wrote.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuTopologyCustom/GpuTopologyCustom.lsl")
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/Shared/Shaders/GpuTopologyCustom/GpuTopologyCustom.lsl")
    file(READ "${source}" text)
    string(FIND "${text}" "// The rank of the nearest other live particle" rule)
    string(FIND "${text}" "// The rank a live slot links to" links)
    if(rule LESS 0 OR links LESS rule)
        message(FATAL_ERROR "GpuTopologyCustom.lsl: the rule graph's part was not found between the ranks and the links")
    endif()
    string(SUBSTRING "${text}" 0 ${rule} ranks)
    string(SUBSTRING "${text}" ${links} -1 links)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/generated/topology-custom/GpuTopologyCustomLinks.lsl.inl" "${ranks}${links}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    target_include_directories(liberafx_topology_order_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated/topology-custom")
    target_compile_definitions(liberafx_topology_order_tests PRIVATE LIBERAFX_TOPOLOGY_CUSTOM_LINKS=1)
endif()
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_topology_backend_tests tests/Interop/InteropTopologyBackendTests.cpp)
    target_link_libraries(liberafx_interop_topology_backend_tests PRIVATE liberafx_native)
    target_compile_features(liberafx_interop_topology_backend_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_topology_backend_tests COMMAND liberafx_interop_topology_backend_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/topo/rules.lfxp")
        set_tests_properties(liberafx_interop_topology_backend_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
if(LIBERAFX_BUILD_INTEROP)
    add_executable(liberafx_interop_adapters_tests tests/Interop/InteropAdaptersTests.cpp)
    target_link_libraries(liberafx_interop_adapters_tests PRIVATE liberafx_block_writer liberafx_native)
    target_compile_features(liberafx_interop_adapters_tests PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
        add_test(NAME liberafx_interop_adapters_tests COMMAND liberafx_interop_adapters_tests
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/samples/CpuRibbonFaceCamera.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/Beam.lfdr"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/SplinePetals.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/procedural/GpuSplinePetals.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/draw-order/per-view-ribbon.lfxp"
            "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/draw-order/per-view-chain-ribbon.lfxp")
        set_tests_properties(liberafx_interop_adapters_tests PROPERTIES SKIP_RETURN_CODE 77)
    endif()
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_interop_topology_backend_tests liberafx_interop_adapters_tests)
