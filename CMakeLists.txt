cmake_minimum_required(VERSION 3.20)
project(SnowyNorthernForest CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(SnowyNorthernForest WIN32
    src/main.cpp
)

target_compile_definitions(SnowyNorthernForest PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

target_link_libraries(SnowyNorthernForest PRIVATE
    d3d11
    dxgi
    d3dcompiler
    windowscodecs
    ole32
)

if(MSVC)
    target_compile_options(SnowyNorthernForest PRIVATE /utf-8)
endif()

# Copy assets next to the executable so relative paths such as
# "assets/heightmap/snowy-forest-heightmap.png" work when running it.
add_custom_command(TARGET SnowyNorthernForest POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/assets
        $<TARGET_FILE_DIR:SnowyNorthernForest>/assets
    COMMENT "Copying assets next to the executable"
    VERBATIM
)

set_target_properties(SnowyNorthernForest PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:SnowyNorthernForest>"
)

