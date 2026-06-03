set(_PAPYRUS_COMPILER_DEFAULT "")
if(EXISTS "D:/Games/12_Mods/Skyrim_tools/Papyrus Compiler/PapyrusCompiler.exe")
    set(_PAPYRUS_COMPILER_DEFAULT "D:/Games/12_Mods/Skyrim_tools/Papyrus Compiler/PapyrusCompiler.exe")
endif()
set(PAPYRUS_COMPILER "${_PAPYRUS_COMPILER_DEFAULT}" CACHE FILEPATH "Path to PapyrusCompiler.exe")

set(_SKYRIM_PAPYRUS_SOURCE_DIR_DEFAULT "")
if(DEFINED ENV{SKYRIM_FOLDER} AND EXISTS "$ENV{SKYRIM_FOLDER}/Data/Scripts/Source/Quest.psc")
    set(_SKYRIM_PAPYRUS_SOURCE_DIR_DEFAULT "$ENV{SKYRIM_FOLDER}/Data/Scripts/Source")
endif()
set(SKYRIM_PAPYRUS_SOURCE_DIR "${_SKYRIM_PAPYRUS_SOURCE_DIR_DEFAULT}" CACHE PATH "Skyrim Papyrus source directory (contains Quest.psc)")

set(PAPYRUS_EXTRA_IMPORT_DIRS "" CACHE STRING "Additional Papyrus import dirs (semicolon-separated)")
set(PAPYRUS_SCRIPTS_SRC "${CMAKE_SOURCE_DIR}/papyrys/Source")
set(PAPYRUS_PEX_DIR "${CMAKE_BINARY_DIR}/papyrus_pex")

set(_PAPYRUS_FLAGS_FILE_DEFAULT "")
if(PAPYRUS_COMPILER)
    get_filename_component(_papyrus_compiler_dir "${PAPYRUS_COMPILER}" DIRECTORY)
    if(EXISTS "${_papyrus_compiler_dir}/TESV_Papyrus_Flags.flg")
        set(_PAPYRUS_FLAGS_FILE_DEFAULT "${_papyrus_compiler_dir}/TESV_Papyrus_Flags.flg")
    endif()
endif()
set(PAPYRUS_FLAGS_FILE "${_PAPYRUS_FLAGS_FILE_DEFAULT}" CACHE FILEPATH "Path to TESV_Papyrus_Flags.flg")

set(THIRD_PARTY_ROOT "${CMAKE_SOURCE_DIR}/third_party")
if(NOT IS_DIRECTORY "${THIRD_PARTY_ROOT}" AND IS_DIRECTORY "${CMAKE_SOURCE_DIR}/resources/third_party")
    set(THIRD_PARTY_ROOT "${CMAKE_SOURCE_DIR}/resources/third_party")
endif()

set(PAPYRUS_IMPORT_DIRS_LIST "${PAPYRUS_SCRIPTS_SRC}")
if(SKYRIM_PAPYRUS_SOURCE_DIR)
    list(APPEND PAPYRUS_IMPORT_DIRS_LIST "${SKYRIM_PAPYRUS_SOURCE_DIR}")
endif()

if(EXISTS "${THIRD_PARTY_ROOT}/skyui-master/dist/Data/Scripts/Source/SKI_ConfigBase.psc")
    list(APPEND PAPYRUS_IMPORT_DIRS_LIST "${THIRD_PARTY_ROOT}/skyui-master/dist/Data/Scripts/Source")
endif()
if(EXISTS "${THIRD_PARTY_ROOT}/skyui-master/dist/Data/Scripts/Headers")
    list(APPEND PAPYRUS_IMPORT_DIRS_LIST "${THIRD_PARTY_ROOT}/skyui-master/dist/Data/Scripts/Headers")
endif()

if(IS_DIRECTORY "${THIRD_PARTY_ROOT}")
    list(APPEND PAPYRUS_IMPORT_DIRS_LIST "${THIRD_PARTY_ROOT}")
endif()
if(EXISTS "${CMAKE_SOURCE_DIR}/external/VRIK/VRIK.psc")
    list(APPEND PAPYRUS_IMPORT_DIRS_LIST "${CMAKE_SOURCE_DIR}/external/VRIK")
endif()
if(EXISTS "${CMAKE_SOURCE_DIR}/external/PapyrusExtenderSSE/Papyrus/Source/scripts/PO3_SKSEFunctions.psc")
    list(APPEND PAPYRUS_IMPORT_DIRS_LIST "${CMAKE_SOURCE_DIR}/external/PapyrusExtenderSSE/Papyrus/Source/scripts")
endif()

if(PAPYRUS_EXTRA_IMPORT_DIRS)
    list(APPEND PAPYRUS_IMPORT_DIRS_LIST ${PAPYRUS_EXTRA_IMPORT_DIRS})
endif()
list(REMOVE_DUPLICATES PAPYRUS_IMPORT_DIRS_LIST)
string(JOIN ";" PAPYRUS_IMPORT_DIRS "${PAPYRUS_IMPORT_DIRS_LIST}")
string(REPLACE ";" "\\;" PAPYRUS_IMPORT_DIRS_ESCAPED "${PAPYRUS_IMPORT_DIRS}")

option(PAPYRUS_COMPILE "Compile Papyrus .psc -> .pex during build" ON)

set(_papyrus_ready TRUE)
if(NOT PAPYRUS_COMPILE)
    set(_papyrus_ready FALSE)
endif()
if(NOT PAPYRUS_COMPILER OR NOT EXISTS "${PAPYRUS_COMPILER}")
    set(_papyrus_ready FALSE)
endif()
if(NOT SKYRIM_PAPYRUS_SOURCE_DIR OR NOT EXISTS "${SKYRIM_PAPYRUS_SOURCE_DIR}/Quest.psc")
    set(_papyrus_ready FALSE)
endif()
if(NOT PAPYRUS_FLAGS_FILE OR NOT EXISTS "${PAPYRUS_FLAGS_FILE}")
    set(_papyrus_ready FALSE)
endif()

if(_papyrus_ready)
    file(MAKE_DIRECTORY "${PAPYRUS_PEX_DIR}")

    set(_papyrus_flags_args "")
    if(PAPYRUS_FLAGS_FILE)
        set(_papyrus_flags_args -f=${PAPYRUS_FLAGS_FILE})
    endif()

    file(GLOB PAPYRUS_PSC_FILES CONFIGURE_DEPENDS "${PAPYRUS_SCRIPTS_SRC}/*.psc")
    set(PAPYRUS_PEX_OUTPUTS "")

    foreach(_psc IN LISTS PAPYRUS_PSC_FILES)
        get_filename_component(_psc_name "${_psc}" NAME_WE)
        set(_pex "${PAPYRUS_PEX_DIR}/${_psc_name}.pex")
        list(APPEND PAPYRUS_PEX_OUTPUTS "${_pex}")

        add_custom_command(
            OUTPUT "${_pex}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${PAPYRUS_PEX_DIR}"
            COMMAND "${PAPYRUS_COMPILER}" "${_psc}" -i=${PAPYRUS_IMPORT_DIRS_ESCAPED} -o=${PAPYRUS_PEX_DIR} ${_papyrus_flags_args}
            DEPENDS "${_psc}"
            COMMENT "Compiling Papyrus: ${_psc_name}.psc -> .pex"
            VERBATIM
        )
    endforeach()

    if(PAPYRUS_PSC_FILES)
        add_custom_target(papyrus_compile DEPENDS ${PAPYRUS_PEX_OUTPUTS})
    else()
        add_custom_target(papyrus_compile
            COMMAND "${CMAKE_COMMAND}" -E echo "Papyrus compilation skipped (no .psc files in ${PAPYRUS_SCRIPTS_SRC})."
            VERBATIM
        )
    endif()
else()
    add_custom_target(papyrus_compile
        COMMAND "${CMAKE_COMMAND}" -E echo "Papyrus compilation skipped (missing prerequisites)."
        COMMAND "${CMAKE_COMMAND}" -E echo "  PAPYRUS_COMPILER='${PAPYRUS_COMPILER}'"
        COMMAND "${CMAKE_COMMAND}" -E echo "  SKYRIM_PAPYRUS_SOURCE_DIR='${SKYRIM_PAPYRUS_SOURCE_DIR}' (needs Quest.psc)"
        COMMAND "${CMAKE_COMMAND}" -E echo "  PAPYRUS_FLAGS_FILE='${PAPYRUS_FLAGS_FILE}' (needs TESV_Papyrus_Flags.flg)"
        VERBATIM
    )
endif()
