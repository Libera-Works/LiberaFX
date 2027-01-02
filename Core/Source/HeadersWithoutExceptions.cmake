# A game of Unreal compiles the modules of its plugins without C++ exceptions, and its editor mostly with them: a try in a header that such a
# module includes breaks packaged games alone. So every header of Core is compiled without exceptions here, by each compiler that builds the tests.
# The web build is left out: it sets its own kind of exceptions, and the other compilers say the same.
if(NOT EMSCRIPTEN)
    # Headers that are left out, with the reason: they use exceptions on purpose. None of the others may include one of them.
    set(LIBERAFX_HEADERS_LEFT_OUT
        liberafx/engine/Host/LbScheduledEventQueue.h          # no memory becomes a result; only sources of Core include it
        liberafx/engine/Host/LbEffectLifecycle.h              # includes the one above
        liberafx/engine/Live/LbWindowsExecutionDebugWorker.h) # a thread of the debugger must not end the program; only Core's C interface
    file(GLOB_RECURSE liberafx_headers CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h")
    foreach(header IN LISTS LIBERAFX_HEADERS_LEFT_OUT)
        if(NOT header IN_LIST liberafx_headers)
            message(FATAL_ERROR "${header} is left out of the check without exceptions, but it does not exist.")
        endif()
    endforeach()
    # This one wants windows.h before it, so it comes last.
    set(liberafx_windows_header liberafx/engine/Live/LbWindowsExecutionDebugClient.h)
    list(REMOVE_ITEM liberafx_headers ${LIBERAFX_HEADERS_LEFT_OUT} ${liberafx_windows_header})
    list(TRANSFORM liberafx_headers REPLACE "(.+)" "#include \"\\1\"\n")
    string(JOIN "" liberafx_includes ${liberafx_headers})
    if(WIN32)
        string(APPEND liberafx_includes "#ifndef NOMINMAX\n#define NOMINMAX\n#endif\n#include <windows.h>\n#include \"${liberafx_windows_header}\"\n")
    endif()
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/without-exceptions.cpp" CONTENT "${liberafx_includes}" @ONLY)
    add_library(liberafx_headers_without_exceptions OBJECT "${CMAKE_CURRENT_BINARY_DIR}/without-exceptions.cpp")
    target_include_directories(liberafx_headers_without_exceptions PRIVATE include)
    target_compile_features(liberafx_headers_without_exceptions PRIVATE cxx_std_${LIBERAFX_CXX_STANDARD})
    if(MSVC)
        # As Unreal does: the library without exceptions too, and a try or a throw (C4530) is an error.
        target_compile_definitions(liberafx_headers_without_exceptions PRIVATE _HAS_EXCEPTIONS=0)
        target_compile_options(liberafx_headers_without_exceptions PRIVATE /we4530)
        # /EHs-c- after the /EHsc of all targets is the warning D9025, and our builds refuse warnings. Visual Studio can leave the first one out.
        if(CMAKE_GENERATOR MATCHES "Visual Studio")
            set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/without-exceptions.cpp" PROPERTIES VS_SETTINGS "ExceptionHandling=false")
        else()
            target_compile_options(liberafx_headers_without_exceptions PRIVATE /EHs-c-)
        endif()
    else()
        target_compile_options(liberafx_headers_without_exceptions PRIVATE -fno-exceptions)
    endif()
endif()
