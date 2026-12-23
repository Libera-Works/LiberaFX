# #259 (docs/design/thread-provider.md): Core never starts a thread of its own; the game hands them over (Threads).
# Fails when a Core source creates one (std::thread / std::jthread objects, std::async, OS thread calls). A line marked
# "#259 exempt" is allowed: the editor-only execution debugger's pipe thread, and the CPU reference of Fluid 3D that only tests include.
# cmake -DCORE=<Core/Source> -P NoCoreThreads.cmake
file(GLOB_RECURSE sources "${CORE}/*.cpp" "${CORE}/*.h")
set(found "")
foreach(source IN LISTS sources)
    file(STRINGS "${source}" lines REGEX "std::j?thread([^:]|$)|std::async|CreateThread|_beginthread|pthread_create")
    foreach(line IN LISTS lines)
        if(NOT line MATCHES "#259 exempt")
            string(APPEND found "\n  ${source}: ${line}")
        endif()
    endforeach()
endforeach()
if(found)
    message(FATAL_ERROR "Core starts its own threads (#259; use the game's Threads):${found}")
endif()
message(STATUS "Core starts no threads of its own.")
