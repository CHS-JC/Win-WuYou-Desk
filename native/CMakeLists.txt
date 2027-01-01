cmake_minimum_required(VERSION 3.25)
project(wuyou_native VERSION 3.4.12 LANGUAGES CXX RC)
option(WUYOU_DEVELOPMENT "Run without changing installed-app registration or Windows startup" ON)
option(WUYOU_ASAN "Build with AddressSanitizer" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: the core starts even if no runtime is installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo,Release>:Embedded>")
# Target Windows 10+ across the native tree so WM_POINTER* and WM_TOUCH APIs are declared.
add_compile_definitions(WINVER=0x0A00 _WIN32_WINNT=0x0A00)
# Release keeps its symbols (a .pdb beside the .exe, not shipped), so a hang or a crash can be
# read; the optimisations are the same.
if(WUYOU_ASAN)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/fsanitize=address>")
    add_link_options("$<$<CONFIG:Release>:/DEBUG;/INCREMENTAL:NO;/OPT:NOICF>")
else()
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/guard:cf>")
    add_link_options(/GUARD:CF /CETCOMPAT "$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF>")
endif()

add_subdirectory(core)
add_subdirectory(dialogs)

option(WUYOU_BUILD_TESTS "Build native regression checks" OFF)
if(WUYOU_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
