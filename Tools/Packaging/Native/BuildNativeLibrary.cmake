# #291: builds liberafx_native for a .NET program that ships it (the editor, the command-line converter; see
# LiberaFxNative.targets). Run as: cmake -DSOURCE_DIR=<Runtime> -DBUILD_DIR=<dir> -DCONFIG=<Debug|Release> -P this file.
# The lock keeps two projects of one solution build from building the same directory at once.
foreach(variable SOURCE_DIR BUILD_DIR CONFIG)
    if(NOT DEFINED ${variable})
        message(FATAL_ERROR "BuildNativeLibrary.cmake needs -D${variable}=...")
    endif()
endforeach()

file(MAKE_DIRECTORY "${BUILD_DIR}")
file(LOCK "${BUILD_DIR}/.liberafx-native-build.lock" GUARD PROCESS TIMEOUT 3600 RESULT_VARIABLE lock_result)
if(NOT lock_result EQUAL 0)
    message(FATAL_ERROR "Cannot lock ${BUILD_DIR} for the native build: ${lock_result}")
endif()

if(NOT EXISTS "${BUILD_DIR}/CMakeCache.txt")
    set(configure_arguments -S "${SOURCE_DIR}" -B "${BUILD_DIR}" -DLIBERAFX_BUILD_TESTS=OFF -DLIBERAFX_BUILD_INTEROP=ON)
    if(NOT CMAKE_HOST_WIN32)
        list(APPEND configure_arguments "-DCMAKE_BUILD_TYPE=${CONFIG}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" ${configure_arguments} RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Configuring the native runtime failed (${result}).")
    endif()
endif()

# The number is needed: Make takes a bare --parallel as no limit and starts every compiler at once, which a machine with little memory
# does not survive (on GitHub's Mac this one step took 19 minutes, later more than the 30 that the job has).
cmake_host_system_information(RESULT cores QUERY NUMBER_OF_LOGICAL_CORES)
# --config is ignored by single-configuration generators.
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIR}" --config "${CONFIG}" --target liberafx_native --parallel "${cores}"
    RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Building the native runtime failed (${result}).")
endif()
