cmake_minimum_required(VERSION 3.16)
project(ProcCmdLine VERSION 1.0.1 LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "本项目仅支持 Windows（纯 Win32 API + GDI+）")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(ProcCmdLine WIN32
    main.cpp
    app.rc
)

target_compile_definitions(ProcCmdLine PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_link_libraries(ProcCmdLine PRIVATE
    user32
    gdi32
    gdiplus
    comctl32
    uxtheme
    dwmapi
    ole32
    oleaut32
    uuid
    wbemuuid
    shell32
)

if(MSVC)
    # 源码为 UTF-8（无 BOM）；/utf-8 保证中文串不被按 ANSI 解析
    target_compile_options(ProcCmdLine PRIVATE /utf-8 /W3 /permissive- /Zc:__cplusplus)
    target_link_options(ProcCmdLine PRIVATE /SUBSYSTEM:WINDOWS /MANIFEST:NO)
    set_property(TARGET ProcCmdLine PROPERTY VS_DPI_AWARE "PerMonitor")
    # 默认静态链接 CRT 之外不做特殊设置；需要单文件分发可打开下面这行
    # set_property(TARGET ProcCmdLine PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_compile_options(ProcCmdLine PRIVATE -municode -finput-charset=UTF-8 -Wall)
endif()

# 输出目录统一到 bin/
set_target_properties(ProcCmdLine PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY        "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG  "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
)

install(TARGETS ProcCmdLine RUNTIME DESTINATION .)