# Offline configure is deliberately separate from dependency provisioning.
# Source overrides prevent FetchContent from invoking Git even on older CMake.
include(FetchContent)

if(REG_OFFLINE)
    set(FETCHCONTENT_FULLY_DISCONNECTED ON)
    set(FETCHCONTENT_UPDATES_DISCONNECTED ON)
endif()

macro(reg_require_cached_dependency name)
    if(REG_OFFLINE)
        string(TOUPPER "${name}" _reg_upper)
        string(TOLOWER "${name}" _reg_lower)
        set(_reg_override "FETCHCONTENT_SOURCE_DIR_${_reg_upper}")
        if(DEFINED ${_reg_override} AND NOT "${${_reg_override}}" STREQUAL "")
            set(_reg_source "${${_reg_override}}")
        else()
            if(NOT DEFINED FETCHCONTENT_BASE_DIR OR "${FETCHCONTENT_BASE_DIR}" STREQUAL "")
                set(_reg_source "${CMAKE_BINARY_DIR}/_deps/${_reg_lower}-src")
            else()
                set(_reg_source "${FETCHCONTENT_BASE_DIR}/${_reg_lower}-src")
            endif()
        endif()
        if(NOT IS_DIRECTORY "${_reg_source}" OR NOT EXISTS "${_reg_source}/CMakeLists.txt")
            message(FATAL_ERROR
                "REG_OFFLINE: missing local ${name} source at ${_reg_source}. "
                "Provision dependencies separately or set -D${_reg_override}=<local source path>. "
                "No network access attempted.")
        endif()
        get_filename_component(_reg_source "${_reg_source}" ABSOLUTE)
        set(${_reg_override} "${_reg_source}")
        unset(_reg_source)
        unset(_reg_override)
        unset(_reg_lower)
        unset(_reg_upper)
    endif()
endmacro()
