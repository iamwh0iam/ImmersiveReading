add_library(PageGenCore STATIC
    tools/pagegen/src/core/pagegen_core.cpp
    tools/pagegen/src/core/pagegen_log.cpp
    tools/pagegen/src/core/pagegen_raw.cpp
    tools/pagegen/src/core/pagegen_render.cpp
    tools/pagegen/src/core/pagegen_spell.cpp
    tools/pagegen/src/core/pagegen_text.cpp
    tools/pagegen/src/core/pagegen_title.cpp
)
target_compile_features(PageGenCore PRIVATE cxx_std_23)
target_compile_definitions(PageGenCore PRIVATE NOMINMAX)
target_include_directories(PageGenCore PUBLIC
    tools/pagegen/src/include
)
target_link_libraries(PageGenCore PUBLIC
    d2d1
    dwrite
    windowscodecs
    ole32
    uuid
)

add_library(PageGenIO STATIC
    tools/pagegen/src/io/pagegen_config.cpp
    tools/pagegen/src/io/pagegen_dds.cpp
    tools/pagegen/src/io/pagegen_image.cpp
    tools/pagegen/src/io/pagegen_io_text.cpp
    tools/pagegen/src/io/pagegen_io_utf8.cpp
    tools/pagegen/src/io/pagegen_io.cpp
)
target_compile_features(PageGenIO PRIVATE cxx_std_23)
target_compile_definitions(PageGenIO PRIVATE NOMINMAX)
target_include_directories(PageGenIO PUBLIC
    tools/pagegen/src/include
)
target_link_libraries(PageGenIO PUBLIC
    Microsoft::DirectXTex
    windowscodecs
    ole32
    uuid
)

add_commonlibsse_plugin(${PROJECT_NAME} SOURCES
    src/plugin.cpp
    src/Logging.cpp
    src/ActiveBookDetector.cpp
    src/HiggsAdapter.cpp
    src/BookTextProvider.cpp
    src/BookPageGen.cpp
    src/BookPagesCache.cpp
    src/BookPageTextureManager.cpp
    src/NiBookPageApplier.cpp
    src/BookFlipController.cpp
    src/VrInput.cpp
    src/UiBlockDetector.cpp
    src/HeldBookReadingRuntime.cpp  
    src/PageGenConfig.cpp
    src/ProxyBookController.cpp
    src/BookOffsetController.cpp
    src/SpellIncantationDb.cpp
    src/SwipeDetector.cpp
    external/HIGGS/higgsinterface001.cpp
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_compile_definitions(${PROJECT_NAME} PRIVATE IR_ENABLE_OPENVR=$<BOOL:${IR_ENABLE_OPENVR}>)
target_precompile_headers(${PROJECT_NAME} PRIVATE include/PCH.h)
target_include_directories(${PROJECT_NAME} PRIVATE
    include
    external/HIGGS
    external/SkyrimVRTools/src
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    PageGenCore
    PageGenIO
    Microsoft::DirectXTex
    d2d1
    dwrite
)

add_executable(PageGen_cli
    tools/pagegen/src/cli/main_pagegen.cpp
)
target_compile_features(PageGen_cli PRIVATE cxx_std_23)
target_compile_definitions(PageGen_cli PRIVATE NOMINMAX)
target_link_libraries(PageGen_cli PRIVATE PageGenCore PageGenIO)
set_target_properties(PageGen_cli PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)

set_target_properties(${PROJECT_NAME} PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}"
)
