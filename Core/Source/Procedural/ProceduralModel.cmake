# LbProceduralPixel.cpp (C entry points) is added by Core/CMakeLists.txt
# (LIBERAFX_EXPORTED_C_SOURCES), which compiles it once for the static library and the native DLL.
target_sources(liberafx_runtime PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/LbPixelInterpreter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelValidation.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelShapes.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelEvenSphere.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelBaseTopology.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelTopology.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelEvaluation.cpp
    # Models that move from a texture (#351).
    ${CMAKE_CURRENT_LIST_DIR}/LbVertexAnimation.cpp)
target_compile_definitions(liberafx_runtime PUBLIC LIBERA_PROCEDURAL_STATIC=1)
