# #349: writes the Fluid 3D shaders (simulation, light grid, draw) as C++ for LbFluid3DReference.h: the whole fluid on the CPU,
# without an engine. Not part of the runtime library. Called by tests/cmake/fluid-3d.cmake, or alone:
#   cmake -DSHADERS=<Core/Shared/Shaders> -DTARGET=<folder> -P Fluid3DReference.cmake
include("${CMAKE_CURRENT_LIST_DIR}/LslToCpp.cmake")
function(liberafx_fluid3d_reference_text path out)
    liberafx_lsl_as_cpp("${path}" text)
    # Colours are read as rgb and a in the draw; LbLslCpp.h knows xyz and w.
    string(REPLACE ").rgb" ").xyz()" text "${text}")
    string(REGEX REPLACE "\\)\\.a([^a-zA-Z0-9_])" ").w\\1" text "${text}")
    set(${out} "${text}" PARENT_SCOPE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
endfunction()
function(liberafx_fluid3d_reference shaders target)
    foreach(shader GpuShared/LiberaMath Fluid3D/Fluid3D Fluid3DVolume/Fluid3DFire Fluid3DVolume/Fluid3DVolume Fluid3DLight/Fluid3DLighting
            Fluid3DLight/Fluid3DLight GpuShared/Random GpuShared/GpuLayout.generated Fluid3DSurfaceEvents/Fluid3DSurfaceEvents)
        get_filename_component(name "${shader}" NAME)
        liberafx_fluid3d_reference_text("${shaders}/${shader}.lsl" text)
        if(name STREQUAL "Fluid3DVolume")
            # Both draws in one: what fluid-3d-volume-lit puts at its insert runs when the scene is lit.
            set(line "LIBERA_INSERT(stepLight)")
            string(FIND "${text}" "${line}" found)
            if(found EQUAL -1)
                message(FATAL_ERROR "Fluid3DVolume.lsl has changed: ${line} is not there.")
            endif()
            liberafx_fluid3d_reference_text("${shaders}/Fluid3DVolumeLit/lit.lsl" lit)
            string(REPLACE "${line}" "if (bound.lit)\n{\n${lit}\n}" text "${text}")
        endif()
        file(WRITE "${target}/${name}.lsl.inl" "${text}")
    endforeach()
endfunction()
if(CMAKE_SCRIPT_MODE_FILE)
    liberafx_fluid3d_reference("${SHADERS}" "${TARGET}")
endif()
