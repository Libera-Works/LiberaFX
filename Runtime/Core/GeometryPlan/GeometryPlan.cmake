# #192: its own library beside liberafx_runtime until a converter writes plans, so the Godot, Unity and native builds do
# not carry it yet. The Unreal module compiles every Core file, this one too (LbUnrealGeometryPlan*.cpp).
add_library(liberafx_geometry_plan STATIC EXCLUDE_FROM_ALL
    ${CMAKE_CURRENT_LIST_DIR}/LbGeometryPlan.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanLayout.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanMesh.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanPacket.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GeometryPlanRun.cpp)
target_link_libraries(liberafx_geometry_plan PUBLIC liberafx_runtime)
target_compile_options(liberafx_geometry_plan PRIVATE ${LIBERAFX_HIDDEN_NAME_ERRORS})
set_target_properties(liberafx_geometry_plan PROPERTIES POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
