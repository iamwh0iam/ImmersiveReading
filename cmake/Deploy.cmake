if(NOT "${DEPLOY_MODS_DIR}" STREQUAL "")
    message(STATUS "SKSE plugin deploy folder: ${IR_DEPLOY_MOD_DIR}")

    # Deploy only the dll and pex to the game folder:
    # - SKSE/Plugins/ImmersiveReading.dll
    # - Scripts/immersivereading_books.pex
    add_custom_target(deploy
        COMMAND "${CMAKE_COMMAND}"
                "-DDIR_OUTPUT_FOLDER=${IR_DEPLOY_MOD_DIR}"
                "-DDIR_DLL_SRC=$<TARGET_FILE:${PROJECT_NAME}>"
                "-DDIR_DLL_NAME=$<TARGET_FILE_NAME:${PROJECT_NAME}>"
                "-DDIR_PEX_PREFERRED=${PAPYRUS_PEX_DIR}/immersivereading_books.pex"
                -P "${CMAKE_SOURCE_DIR}/cmake/deploy_selected_files.cmake"
        DEPENDS "${PROJECT_NAME}" papyrus_compile
        COMMENT "[${PROJECT_NAME}] Deploying runtime files into: ${IR_DEPLOY_MOD_DIR}"
        VERBATIM
    )
else()
    add_custom_target(deploy
        COMMAND "${CMAKE_COMMAND}" -E echo "Deploy skipped: DEPLOY_MODS_DIR is empty."
        VERBATIM
    )
endif()
