# LbProceduralModel.cpp and LbProceduralPixel.cpp (the C entry points) are added by Runtime/CMakeLists.txt
# (LIBERAFX_EXPORTED_C_SOURCES), which compiles them once for the static library and the native DLL.
target_sources(liberafx_runtime PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelValidation.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelShapes.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelBaseTopology.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelTopology.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelNormals.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ProceduralModelEvaluation.cpp)
target_compile_definitions(liberafx_runtime PUBLIC LIBERA_PROCEDURAL_STATIC=1)
