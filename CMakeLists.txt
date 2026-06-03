cmake_minimum_required(VERSION 3.21)

project(ImmersiveReading VERSION 0.0.1 LANGUAGES CXX)
find_package(CommonLibSSE CONFIG REQUIRED)
find_package(directxtex CONFIG REQUIRED)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake")

include(ProjectOptions)
include(PluginTargets)
include(Papyrus)
include(Deploy)
include(Staging)

add_dependencies(${PROJECT_NAME} papyrus_compile)
