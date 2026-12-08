cmake_minimum_required(VERSION 3.20)
project(HtmlToApkBuilder LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(HtmlToApkBuilder WIN32
    src/main.cpp
    src/theme.cpp
    src/backend.cpp
    src/native_engine.cpp
    src/dialogs.cpp
    src/app_window.cpp
    res/app.rc
)

target_compile_definitions(HtmlToApkBuilder PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if (MSVC)
    target_compile_options(HtmlToApkBuilder PRIVATE /W4 /utf-8 /EHsc)
endif()

target_link_libraries(HtmlToApkBuilder PRIVATE
    d2d1
    dwrite
    windowscodecs
    dwmapi
    comctl32
    comdlg32
    shell32
    ole32
    advapi32
    winhttp
    bcrypt
    user32
    gdi32
)

set_target_properties(HtmlToApkBuilder PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.."
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/.."
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/.."
)
