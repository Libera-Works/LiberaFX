# Native test registration for the "cpu-particles" feature (Tools/test-features.json).
# Included by Core/CMakeLists.txt when LIBERAFX_BUILD_TESTS is ON; see Core/tests/cmake/README.txt.
add_executable(liberafx_cpu_particle_tests tests/Particles/CpuParticleTests.cpp)
add_executable(liberafx_cpu_particle_batch_tests tests/Particles/CpuParticleBatchTests.cpp)
target_link_libraries(liberafx_cpu_particle_batch_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    set(batch "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/batch")
    # Five processes, so that they run side by side: together they need more than 6 minutes under ASan on GitHub.
    # The last package of each is the one that stays on the interpreter.
    set(fallback "${batch}/CpuBatch-fallback.lfxp")
    add_test(NAME liberafx_cpu_particle_batch_tests COMMAND liberafx_cpu_particle_batch_tests
        --aot "${batch}/CpuFountain-1000.lfxp" "${batch}/CpuFountain-aot-1000.lfxp"
        --aot "${batch}/CpuFountain-retirement.lfxp" "${batch}/CpuFountain-aot-retirement.lfxp"
        --unused-operation "${batch}/CpuFountain-1000.lfxp"
        "${batch}/CpuFountain-1000.lfxp" "${batch}/CpuFountain-retirement.lfxp"
        "${batch}/CpuMatrix-1000.lfxp" "${batch}/CpuFountain-move-1000.lfxp"
        "${batch}/comparison/engine-fountain-visual.lfxp" "${batch}/comparison/engine-fountain-sim-1k.lfxp"
        --moving "${batch}/comparison/engine-fountain-sim-1k.lfxp"
        --capacity "${batch}/comparison/engine-fountain-points-500x1k.lfxp"
        "${fallback}")
    add_test(NAME liberafx_cpu_particle_batch_logic_tests COMMAND liberafx_cpu_particle_batch_tests
        "${batch}/CpuLogical-gates.lfxp" "${batch}/CpuLogical-numbers.lfxp"
        "${batch}/CpuLogical-aot-gates.lfxp" "${batch}/CpuLogical-aot-numbers.lfxp"
        --optimized "${batch}/CpuLogical-gates.lfxp" "${batch}/CpuLogical-aot-gates.lfxp"
        --optimized "${batch}/CpuLogical-numbers.lfxp" "${batch}/CpuLogical-aot-numbers.lfxp"
        --count-error "${batch}/CpuLogical-late-error.lfxp"
        "${fallback}")
    add_test(NAME liberafx_cpu_particle_batch_event_tests COMMAND liberafx_cpu_particle_batch_tests
        "${batch}/CpuBatch-math.lfxp" "${batch}/CpuBirth-zero-life.lfxp"
        --birth-divide "${batch}/CpuBirth-divide.lfxp" --birth-mixed "${batch}/CpuBirth-mixed.lfxp"
        "${batch}/CpuBirth-neighbor.lfxp" --spawn-fallback "${batch}/CpuBirth-unsupported.lfxp" --divide-zero "${batch}/CpuBatch-divide-zero.lfxp"
        --mixed-error "${batch}/CpuBatch-error-order.lfxp" --late-error "${batch}/CpuBatch-late-error.lfxp"
        --far-edges "${batch}/CpuBatch-far-edges.lfxp"
        --own "${batch}/CpuOwn-values.lfxp" --own-error "${batch}/CpuOwn-late-error.lfxp"
        "${batch}/CpuCompare-signals.lfxp" "${batch}/CpuCompare-move.lfxp" --batched-looks "${batch}/CpuCompare-select.lfxp" --batched "${batch}/CpuCompare-variables.lfxp" --batched "${batch}/CpuCompare-variables-swap.lfxp" --batched "${batch}/CpuCompare-point-sets.lfxp" --select-error "${batch}/CpuCompare-select-error.lfxp" --compare-error "${batch}/CpuCompare-late-error.lfxp"
        "${fallback}")
    add_test(NAME liberafx_cpu_particle_batch_signal_tests COMMAND liberafx_cpu_particle_batch_tests
        "${batch}/CpuEventRainSplash.lfxp" "${batch}/CpuEvents-dense.lfxp" "${batch}/CpuBatch-shared.lfxp" "${batch}/CpuBranch-signals.lfxp"
        "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/fallback/cpu-particles.lfxp"
        "${batch}/CpuGameIo-properties.lfxp" "${batch}/CpuGameIo-signals.lfxp" "${batch}/CpuGameIo-default-signals.lfxp"
        "${batch}/CpuGameIo-dense.lfxp" "${batch}/CpuGameIo-unheard.lfxp" --compare-error "${batch}/CpuGameIo-late-error.lfxp"
        --phases "${batch}/CpuPhase-branches.lfxp"
        "${batch}/CpuConstraintCloth.lfxp" "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/constraint/constraint-rope.lfxp" --any "${batch}/CpuCollideRain.lfxp"
        "${fallback}")
    # This one package takes longer than all of the test above.
    add_test(NAME liberafx_cpu_particle_batch_group_tests COMMAND liberafx_cpu_particle_batch_tests
        --group-replay "${batch}/CpuGameIo-group-late-error.lfxp" "${fallback}")
else()
    add_test(NAME liberafx_cpu_particle_batch_tests COMMAND liberafx_cpu_particle_batch_tests)
    add_test(NAME liberafx_cpu_particle_batch_logic_tests COMMAND liberafx_cpu_particle_batch_tests)
    add_test(NAME liberafx_cpu_particle_batch_event_tests COMMAND liberafx_cpu_particle_batch_tests)
    add_test(NAME liberafx_cpu_particle_batch_signal_tests COMMAND liberafx_cpu_particle_batch_tests)
    add_test(NAME liberafx_cpu_particle_batch_group_tests COMMAND liberafx_cpu_particle_batch_tests)
endif()
# Every fixture runs on 1, 2 and 8 lanes (#151): more than 6 minutes under ASan on the CI.
set_tests_properties(liberafx_cpu_particle_batch_tests liberafx_cpu_particle_batch_logic_tests liberafx_cpu_particle_batch_event_tests
    liberafx_cpu_particle_batch_signal_tests liberafx_cpu_particle_batch_group_tests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
# #316: Current Phase and Phase Time in the particle stages are the owner's.
add_executable(liberafx_cpu_particle_phase_tests tests/Particles/CpuParticlePhaseTests.cpp)
target_link_libraries(liberafx_cpu_particle_phase_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_cpu_particle_phase_tests COMMAND liberafx_cpu_particle_phase_tests "${batch}/CpuPhase.lfxp" "${batch}/CpuPhase.ids")
else()
    add_test(NAME liberafx_cpu_particle_phase_tests COMMAND liberafx_cpu_particle_phase_tests)
endif()
set_tests_properties(liberafx_cpu_particle_phase_tests PROPERTIES SKIP_RETURN_CODE 77)
# #389: Time in the particle stages is the owner's.
add_executable(liberafx_cpu_particle_stage_time_tests tests/Particles/CpuParticleStageTimeTests.cpp)
target_link_libraries(liberafx_cpu_particle_stage_time_tests PRIVATE liberafx_runtime)
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_cpu_particle_stage_time_tests COMMAND liberafx_cpu_particle_stage_time_tests "${batch}/CpuStageTime.lfxp" "${batch}/CpuStageTime.ids")
else()
    add_test(NAME liberafx_cpu_particle_stage_time_tests COMMAND liberafx_cpu_particle_stage_time_tests)
endif()
set_tests_properties(liberafx_cpu_particle_stage_time_tests PROPERTIES SKIP_RETURN_CODE 77)
target_link_libraries(liberafx_cpu_particle_tests PRIVATE liberafx_runtime)
add_test(NAME liberafx_cpu_particle_tests COMMAND liberafx_cpu_particle_tests)
# #255: the same program with the compiler packages its other checks need (native-fixture-ctest).
if(LIBERAFX_RUNTIME_FIXTURE_ROOT)
    add_test(NAME liberafx_cpu_particle_fixture_tests
        COMMAND liberafx_cpu_particle_tests "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/cpu/cpu-particles.lfxp")
    add_test(NAME liberafx_cpu_particle_material_fixture_tests
        COMMAND liberafx_cpu_particle_tests --material "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/pm/TwoParticles.lfxp")
    add_test(NAME liberafx_cpu_particle_material_z_fixture_tests
        COMMAND liberafx_cpu_particle_tests --material-z "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/pm/RendererLinked.lfxp")
    add_test(NAME liberafx_cpu_particle_material_high_fixture_tests
        COMMAND liberafx_cpu_particle_tests --material-high "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/pm/HighCustomSlot.lfxp")
    add_test(NAME liberafx_cpu_particle_material_dynamic_fixture_tests
        COMMAND liberafx_cpu_particle_tests --material-dynamic "${LIBERAFX_RUNTIME_FIXTURE_ROOT}/pm/DynamicCustom.lfxp")
endif()
# #255: these read compiler fixtures (native-fixture-ctest).
liberafx_fixture_tests(liberafx_cpu_particle_fixture_tests liberafx_cpu_particle_material_fixture_tests
    liberafx_cpu_particle_material_z_fixture_tests liberafx_cpu_particle_material_high_fixture_tests
    liberafx_cpu_particle_material_dynamic_fixture_tests
    liberafx_cpu_particle_batch_tests liberafx_cpu_particle_batch_logic_tests liberafx_cpu_particle_batch_event_tests liberafx_cpu_particle_batch_signal_tests liberafx_cpu_particle_batch_group_tests
    liberafx_cpu_particle_phase_tests liberafx_cpu_particle_stage_time_tests)
