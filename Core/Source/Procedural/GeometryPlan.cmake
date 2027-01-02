# #192. GeometryPlanPreview.cpp (C entry points) is added by Core/CMakeLists.txt (LIBERAFX_EXPORTED_C_SOURCES), which
# compiles it once for the static library and the native DLL.
target_sources(liberafx_runtime PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/LbGeometryPlan.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LbVertexRules.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanFill.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanLayout.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanMesh.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanPacket.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanPointSet.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanRun.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanSweep.cpp
    ${CMAKE_CURRENT_LIST_DIR}/SurfaceFill.cpp)
