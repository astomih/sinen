# Adapted for the compiler and host generators built by Sinen.
#
# Tools used to generate source during the build:
#

# PCH header for tools that use slang core types
set(SLANG_TOOLS_PCH ${slang_SOURCE_DIR}/source/core/slang-basic.h)

add_custom_target(
    all-generators
    COMMENT "meta target which depends on all generators"
)
set_target_properties(all-generators PROPERTIES FOLDER generators)

if(CMAKE_HOST_WIN32)
    set(CMAKE_HOST_EXECUTABLE_SUFFIX ".exe")
else()
    set(CMAKE_HOST_EXECUTABLE_SUFFIX "")
endif()
function(generator dir)
    if(SLANG_GENERATORS_PATH)
        cmake_parse_arguments(ARG "" "TARGET_NAME" "" ${ARGN})
        if(ARG_TARGET_NAME)
            set(target ${ARG_TARGET_NAME})
        else()
            get_filename_component(target ${dir} NAME)
        endif()
        add_executable(${target} IMPORTED GLOBAL)
        set_property(
            TARGET ${target}
            PROPERTY
                IMPORTED_LOCATION
                    "${SLANG_GENERATORS_PATH}/${target}${CMAKE_HOST_EXECUTABLE_SUFFIX}"
        )
    else()
        # Check if using compiler-core to enable PCH
        string(FIND "${ARGN}" "compiler-core" HAS_COMPILER_CORE)
        if(${HAS_COMPILER_CORE} GREATER -1)
            set(PCH_ARGS PRECOMPILE_HEADERS ${SLANG_TOOLS_PCH})
        else()
            set(PCH_ARGS "")
        endif()
        slang_add_target(
            ${dir}
            EXECUTABLE
            EXCLUDE_FROM_ALL
            USE_FEWER_WARNINGS
            LINK_WITH_PRIVATE core
            OUTPUT_DIR generators
            REQUIRED_BY all-generators
            FOLDER generators
            INSTALL_COMPONENT generators
            EXPORT_SET_NAME SlangGeneratorTargets
            ${PCH_ARGS}
            ${ARGN}
        )
    endif()
endfunction()

if(NOT SLANG_OVERRIDE_LUA_PATH)
    generator(
        slang-fiddle
        LINK_WITH_PRIVATE
        compiler-core
        INCLUDE_DIRECTORIES_PUBLIC
        ${slang_SOURCE_DIR}/external
    )
else()
    generator(
        slang-fiddle
        LINK_WITH_PRIVATE
        compiler-core
        INCLUDE_DIRECTORIES_PUBLIC
        ${SLANG_OVERRIDE_LUA_PATH}
    )
endif()
generator(slang-embed)
generator(slang-generate USE_FEWER_WARNINGS)
generator(slang-lookup-generator LINK_WITH_PRIVATE compiler-core)
generator(slang-capability-generator LINK_WITH_PRIVATE compiler-core)
generator(slang-spirv-embed-generator LINK_WITH_PRIVATE compiler-core)
generator(
    ${slang_SOURCE_DIR}/source/slangc
    TARGET_NAME
    slang-bootstrap
    USE_FEWER_WARNINGS
    EXTRA_COMPILE_DEFINITIONS_PRIVATE
    SLANG_BOOTSTRAP=1
    LINK_WITH_PUBLIC
    slang-without-embedded-core-module
    LINK_WITH_PRIVATE
    prelude
    slang-capability-lookup
    slang-lookup-tables
    Threads::Threads
)
