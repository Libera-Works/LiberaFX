# The live preview library (#574 step 7): an engine's side of the connection with the LIBERA FX editor. A library of its own,
# never part of liberafx_runtime or liberafx_native: a shipped game does not contain it. Built only for who links it.
add_library(liberafx_live_preview STATIC EXCLUDE_FROM_ALL
    "${CMAKE_CURRENT_LIST_DIR}/LbPreviewTrust.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/LbPreviewDiscovery.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/LbPreviewMessages.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/LbLivePreviewSession.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/LbLivePreviewInterop.cpp")
target_link_libraries(liberafx_live_preview PUBLIC liberafx_runtime Threads::Threads)
target_compile_features(liberafx_live_preview PUBLIC cxx_std_${LIBERAFX_CXX_STANDARD})
set_target_properties(liberafx_live_preview PROPERTIES POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
