message(STATUS "${PROJECT_NAME} staging root: ${HW_STAGE_ROOT}")

add_custom_target(stage
    COMMAND "${CMAKE_COMMAND}" -E remove_directory "${HW_STAGE_ROOT}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${HW_STAGE_ROOT}"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
            "${HW_MODSRC_DIR}"
            "${HW_STAGE_ROOT}"

    COMMAND "${CMAKE_COMMAND}" -E make_directory "${HW_STAGE_SKSE_PLUGINS}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:${PROJECT_NAME}>"
            "${HW_STAGE_SKSE_PLUGINS}/$<TARGET_FILE_NAME:${PROJECT_NAME}>"

    COMMAND "${CMAKE_COMMAND}"
            "-DPAPYRUS_PEX_DIR=${PAPYRUS_PEX_DIR}"
            "-DPAPYRUS_PEX_DST=${HW_STAGE_ROOT}/Scripts"
            -P "${CMAKE_SOURCE_DIR}/cmake/copy_papyrus_pex.cmake"
    COMMAND "${CMAKE_COMMAND}"
            "-DPAPYRUS_PSC_DIR=${PAPYRUS_SCRIPTS_SRC}"
            "-DPAPYRUS_PSC_DST=${HW_STAGE_ROOT}/Scripts/Source"
            -P "${CMAKE_SOURCE_DIR}/cmake/copy_papyrus_psc.cmake"

    DEPENDS ${PROJECT_NAME}
    COMMENT "[${PROJECT_NAME}] Staging mod into: ${HW_STAGE_ROOT}"
    VERBATIM
)

set(HW_PACKAGE_ARCHIVE "${CMAKE_BINARY_DIR}/Immersive Reading.zip")
set(HW_PACKAGE_ROOT "${CMAKE_BINARY_DIR}/_mod")

add_custom_target(package_mod
    COMMAND "${CMAKE_COMMAND}" -E echo "${PROJECT_NAME}: packaging staged mod into zip"
    COMMAND "${CMAKE_COMMAND}" -E chdir "${HW_PACKAGE_ROOT}" "${CMAKE_COMMAND}" -E tar "cf" "${HW_PACKAGE_ARCHIVE}" --format=zip "Immersive Reading"
    DEPENDS stage
    COMMENT "Packaging staged mod into: ${HW_PACKAGE_ARCHIVE}"
    VERBATIM
)
