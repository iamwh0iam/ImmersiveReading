set(DEPLOY_MODS_DIR "" CACHE PATH "Mod manager mods directory")
set(IR_DEPLOY_MOD_NAME "Immersive Reading" CACHE STRING "Deployed mod folder name")
set(IR_DEPLOY_MOD_DIR "${DEPLOY_MODS_DIR}/${IR_DEPLOY_MOD_NAME}")

set(HW_MODSRC_DIR "${CMAKE_SOURCE_DIR}/mod" CACHE PATH "Mod staging source directory")

set(HW_STAGE_ROOT "${CMAKE_BINARY_DIR}/_mod/Immersive Reading" CACHE PATH "Staging root")
set(HW_STAGE_SKSE "${HW_STAGE_ROOT}/SKSE")
set(HW_STAGE_SKSE_PLUGINS "${HW_STAGE_SKSE}/Plugins")

option(IR_ENABLE_OPENVR "Enable OpenVR input path" ON)
