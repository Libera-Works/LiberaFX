# The live preview library (#574 step 7): an engine's side of the connection with the LIBERA FX editor. A library of its own,
# never part of liberafx_runtime or liberafx_native: a shipped game does not contain it. Built only for who links it.
set(_liberafx_live_preview_sources
    "${CMAKE_CURRENT_LIST_DIR}/LbPreviewTrust.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/LbPreviewDiscovery.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/LbPreviewMessages.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/LbLivePreviewSession.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/LbLivePreviewInterop.cpp")
add_library(liberafx_live_preview STATIC EXCLUDE_FROM_ALL ${_liberafx_live_preview_sources})
target_link_libraries(liberafx_live_preview PUBLIC liberafx_runtime Threads::Threads)
target_compile_features(liberafx_live_preview PUBLIC cxx_std_${LIBERAFX_CXX_STANDARD})
set_target_properties(liberafx_live_preview PROPERTIES POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# The same library for an engine that loads native code at run time (Unity's editor): liberafx_live_preview.dll beside
# liberafx_native.dll. It has its own copy of the Core parts it uses, so no handle of the other library may go into it.
if(LIBERAFX_BUILD_INTEROP)
    add_library(liberafx_live_preview_shared SHARED ${_liberafx_live_preview_sources})
    target_link_libraries(liberafx_live_preview_shared PRIVATE liberafx_runtime Threads::Threads)
    target_compile_features(liberafx_live_preview_shared PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(WIN32)
        target_compile_definitions(liberafx_live_preview_shared PRIVATE "LIBERA_LIVE_PREVIEW_API=__declspec(dllexport)")
    else()
        target_compile_definitions(liberafx_live_preview_shared PRIVATE "LIBERA_LIVE_PREVIEW_API=__attribute__((visibility(\"default\")))")
    endif()
    # The import library gets another name, because the static library has this one.
    set_target_properties(liberafx_live_preview_shared PROPERTIES OUTPUT_NAME liberafx_live_preview
        ARCHIVE_OUTPUT_NAME liberafx_live_preview_shared PDB_NAME liberafx_live_preview_shared
        CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
endif()
