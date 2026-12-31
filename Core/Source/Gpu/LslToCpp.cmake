# Writes a portable shader source (.lsl) as C++ for LbLslCpp.h, at configure time and again when the source changes:
# float literals get an f suffix, a swizzle .xyz becomes the call .xyz(), `inout T name` becomes `T& name`, and LIBERA_LOOP goes.
include_guard(GLOBAL)
# The C++ text of `source` in the variable `result`.
function(liberafx_lsl_as_cpp source result)
    file(READ "${source}" text)
    string(REGEX REPLACE "([0-9]+\\.[0-9]+(e[-+]?[0-9]+)?)([^0-9a-zA-Z_])" "\\1f\\3" text "${text}")
    string(REGEX REPLACE "\\.([xyzw][xyzw]+)([^a-zA-Z0-9_(])" ".\\1()\\2" text "${text}")
    string(REPLACE "LIBERA_LOOP " "" text "${text}")
    string(REGEX REPLACE "inout ([A-Za-z0-9_]+) " "\\1& " text "${text}")
    set(${result} "${text}" PARENT_SCOPE)
endfunction()
function(liberafx_lsl_to_cpp source target)
    liberafx_lsl_as_cpp("${source}" text)
    file(WRITE "${target}" "${text}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
endfunction()
