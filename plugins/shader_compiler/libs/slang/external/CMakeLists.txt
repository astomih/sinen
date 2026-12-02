# Adapted for the compiler and host generators built by Sinen.
# Don't let all these packages spam up with status messages, filter to only the
# important stuff.
# Don't change things however if the user has explicitly set
# CMAKE_MESSAGE_LOG_LEVEL
set(set_cmake_log_level FALSE)
if(NOT CMAKE_MESSAGE_LOG_LEVEL)
    set(set_cmake_log_level TRUE)
    set(CMAKE_MESSAGE_LOG_LEVEL NOTICE)
endif()

if(${CMAKE_VERSION} VERSION_GREATER_EQUAL "3.25")
    set(system SYSTEM)
else()
    message(
        STATUS
        "CMake 3.25 is required to suppress warnings originating in headers in external/ but you are using ${CMAKE_VERSION}, be prepared for some warnings"
    )
    set(system)
endif()

# Similarly, disable warnings for external projects
if(NOT SLANG_ENABLE_EXTERNAL_COMPILER_WARNINGS)
    if(NOT MSVC)
        add_compile_options(-w)
    endif()
endif()

# On MSVC with ASAN, /fsanitize=address embeds annotate_string /
# annotate_vector markers per object file. The linker rejects a mix of
# instrumented and non-instrumented objects with LNK2038, so every external
# subproject must be compiled with the same flag.
#
# BUILDSYSTEM_TARGETS only lists targets defined directly in a directory, not
# in subdirectories. slang_apply_asan_to_dir() recurses into SUBDIRECTORIES
# so every library target (e.g. SPIRV-Tools.lib under spirv-tools/source/) is
# covered. Call it after each add_subdirectory() that needs ASAN propagation.
if(SLANG_ENABLE_ASAN AND MSVC)
    function(slang_get_all_targets result_var dir)
        get_directory_property(_targets DIRECTORY "${dir}" BUILDSYSTEM_TARGETS)
        get_directory_property(_subdirs DIRECTORY "${dir}" SUBDIRECTORIES)
        set(_all ${_targets})
        foreach(_subdir ${_subdirs})
            slang_get_all_targets(_sub "${_subdir}")
            list(APPEND _all ${_sub})
        endforeach()
        set(${result_var} ${_all} PARENT_SCOPE)
    endfunction()

    function(slang_apply_asan_to_dir dir)
        slang_get_all_targets(_targets "${dir}")
        foreach(_t ${_targets})
            get_target_property(_type ${_t} TYPE)
            if(
                _type STREQUAL "STATIC_LIBRARY"
                OR _type STREQUAL "SHARED_LIBRARY"
                OR _type STREQUAL "MODULE_LIBRARY"
                OR _type STREQUAL "OBJECT_LIBRARY"
                OR _type STREQUAL "EXECUTABLE"
            )
                # /wd5072 suppresses "ASAN enabled without debug information
                # emission" — external Release builds have no /Zi, and their
                # /WX would turn C5072 into a fatal error otherwise.
                target_compile_options(${_t} PRIVATE /fsanitize=address /wd5072)
            endif()
        endforeach()
    endfunction()
endif()

# Unordered dense
if(NOT ${SLANG_USE_SYSTEM_UNORDERED_DENSE})
    if(NOT SLANG_OVERRIDE_UNORDERED_DENSE_PATH)
        add_subdirectory(unordered_dense EXCLUDE_FROM_ALL ${system})
    else()
        add_subdirectory(
            ${SLANG_OVERRIDE_UNORDERED_DENSE_PATH}/unordered_dense
            unordered_dense
            EXCLUDE_FROM_ALL
            ${system}
        )
    endif()
endif()

# Miniz
if(NOT ${SLANG_USE_SYSTEM_MINIZ})
    if(NOT SLANG_OVERRIDE_MINIZ_PATH)
        add_subdirectory(miniz EXCLUDE_FROM_ALL ${system})
    else()
        add_subdirectory(
            ${SLANG_OVERRIDE_MINIZ_PATH}/miniz
            miniz
            EXCLUDE_FROM_ALL
            ${system}
        )
    endif()
    set_property(TARGET miniz PROPERTY POSITION_INDEPENDENT_CODE ON)
    # Work around https://github.com/richgel999/miniz/pull/292
    get_target_property(miniz_c_launcher miniz C_COMPILER_LAUNCHER)
    if(MSVC AND miniz_c_launcher MATCHES "ccache")
        set_property(TARGET miniz PROPERTY C_COMPILER_LAUNCHER)
        set_property(TARGET miniz PROPERTY MSVC_DEBUG_INFORMATION_FORMAT "")
    endif()
endif()

# LZ4
if(NOT ${SLANG_USE_SYSTEM_LZ4})
    set(LZ4_BUNDLED_MODE ON)
    if(NOT SLANG_OVERRIDE_LZ4_PATH)
        add_subdirectory(lz4/build/cmake EXCLUDE_FROM_ALL ${system})
    else()
        add_subdirectory(
            ${SLANG_OVERRIDE_LZ4_PATH}/lz4/build/cmake
            lz4/build/cmake
            EXCLUDE_FROM_ALL
            ${system}
        )
    endif()
    if(MSVC)
        target_compile_options(
            lz4_static
            PRIVATE /wd5045 /wd4820 /wd4711 /wd6385 /wd6262
        )
    endif()
endif()

# cmark-gfm (CommonMark / GFM Markdown parser, swiftlang fork)
set(CMARK_LIB_FUZZER OFF)
set(CMARK_FUZZ_QUADRATIC OFF)
set(_prev_BUILD_TESTING ${BUILD_TESTING})
set(_prev_BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS})
set(BUILD_TESTING OFF)
set(BUILD_SHARED_LIBS OFF)
if(NOT SLANG_OVERRIDE_CMARK_PATH)
    add_subdirectory(cmark EXCLUDE_FROM_ALL ${system})
else()
    add_subdirectory(
        ${SLANG_OVERRIDE_CMARK_PATH}/cmark
        cmark
        EXCLUDE_FROM_ALL
        ${system}
    )
endif()
set(BUILD_TESTING ${_prev_BUILD_TESTING})
set(BUILD_SHARED_LIBS ${_prev_BUILD_SHARED_LIBS})

# fast_float headers (header-only). Mark as a system include so the
# bundled headers don't trip Slang's extra warnings / -Werror.
add_library(fast_float INTERFACE)
target_include_directories(
    fast_float
    ${system}
    INTERFACE "${CMAKE_CURRENT_LIST_DIR}/fast_float/include"
)

# SPIRV-Headers
# Avoid using ${system} intentionally in `add_subdirectory`, because if we do, it will end up using
# spirv.h installed in the system directory on MacOS.
if(NOT TARGET SPIRV-Headers)
    if(SLANG_USE_SYSTEM_SPIRV_HEADERS)
        if(SLANG_OVERRIDE_SPIRV_HEADERS_PATH)
            message(
                WARNING
                "SLANG_OVERRIDE_SPIRV_HEADERS_PATH does nothing when SLANG_USE_SPIRV_HEADERS is set"
            )
        endif()
    elseif(SLANG_OVERRIDE_SPIRV_HEADERS_PATH)
        add_subdirectory(
            ${SLANG_OVERRIDE_SPIRV_HEADERS_PATH}/spirv-headers
            spirv-headers
            EXCLUDE_FROM_ALL
        )
    else()
        add_subdirectory(spirv-headers EXCLUDE_FROM_ALL)
    endif()
endif()

# Tidy things up:

# Restore log level if we set it
if(set_cmake_log_level)
    unset(CMAKE_MESSAGE_LOG_LEVEL)
endif()

# for this directory and all subdirectories, prepend
# `external/` to the IDE FOLDER property to every target
function(make_external dir)
    get_property(external_targets DIRECTORY ${dir} PROPERTY BUILDSYSTEM_TARGETS)
    foreach(external_target ${external_targets})
        get_property(folder TARGET ${external_target} PROPERTY FOLDER)
        set_property(
            TARGET ${external_target}
            PROPERTY FOLDER "external/${folder}"
        )
    endforeach()

    get_property(subdirs DIRECTORY ${dir} PROPERTY SUBDIRECTORIES)
    foreach(subdir ${subdirs})
        make_external(${subdir})
    endforeach()
endfunction()
make_external(.)
