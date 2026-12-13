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
)

if(MSVC)
    target_compile_options(SnowyNorthernForest PRIVATE /utf-8)
endif()
