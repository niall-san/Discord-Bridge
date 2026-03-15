# =============================================================================
# generate_implib.cmake — Generate a MSVC import library (.lib) from a DLL
# =============================================================================
# Usage:
#   cmake -DDLL_PATH=<path/to/name.dll>
#         -DDUMPBIN=<path/to/dumpbin.exe>
#         -DLIB_EXE=<path/to/lib.exe>
#         -DOUTPUT_DIR=<output directory>
#         -DLIB_NAME=<library name without extension>
#         -P generate_implib.cmake
# =============================================================================

if(NOT EXISTS "${DLL_PATH}")
    message(FATAL_ERROR "DLL not found: ${DLL_PATH}")
endif()

# ---- Extract exported symbols using dumpbin ----
execute_process(
    COMMAND "${DUMPBIN}" /exports "${DLL_PATH}"
    OUTPUT_VARIABLE _exports
    RESULT_VARIABLE _rc
)

if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "dumpbin /exports failed on ${DLL_PATH}")
endif()

# ---- Parse exported function/data names ----
# dumpbin output format:
#   ordinal hint RVA      name
#         1    0 001234AB some_function_name
string(REPLACE "\n" ";" _lines "${_exports}")
set(_funcs "")
set(_in_exports FALSE)

foreach(_line IN LISTS _lines)
    if(_line MATCHES "ordinal[ \t]+hint[ \t]+RVA[ \t]+name")
        set(_in_exports TRUE)
        continue()
    endif()
    if(_in_exports)
        # Match: ordinal  hint  RVA  name
        if(_line MATCHES "^[ \t]+[0-9]+[ \t]+[0-9A-Fa-f]+[ \t]+[0-9A-Fa-f]+[ \t]+([^ \t\r\n]+)")
            list(APPEND _funcs "${CMAKE_MATCH_1}")
        elseif(_line MATCHES "Summary")
            break()
        endif()
    endif()
endforeach()

list(LENGTH _funcs _count)
message(STATUS "  ${_count} exports found in ${LIB_NAME}.dll")

if(_count EQUAL 0)
    message(FATAL_ERROR "No exports found in ${DLL_PATH}")
endif()

# ---- Write .def file ----
set(_def "LIBRARY \"${LIB_NAME}.dll\"\nEXPORTS\n")
foreach(_f IN LISTS _funcs)
    string(APPEND _def "    ${_f}\n")
endforeach()

set(_def_path "${OUTPUT_DIR}/${LIB_NAME}.def")
file(WRITE "${_def_path}" "${_def}")

# ---- Generate .lib import library ----
execute_process(
    COMMAND "${LIB_EXE}" "/def:${_def_path}" "/out:${OUTPUT_DIR}/${LIB_NAME}.lib" /machine:x64
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _err
)

if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "lib.exe failed:\n${_err}")
endif()

message(STATUS "  Generated ${OUTPUT_DIR}/${LIB_NAME}.lib")
