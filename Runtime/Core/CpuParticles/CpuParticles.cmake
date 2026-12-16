target_sources(liberafx_runtime PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticles.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticlePackage.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleNodes.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticlePointSets.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleSimulation.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleBatch.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleBatchKernels.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleBatchUpdate.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleParallel.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleSlots.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleRenderBlend.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleConstraints.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleConstrainedPoints.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleHost.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleHostPointSets.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleGather.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbCpuParticleStatistics.cpp)
