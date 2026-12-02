cmake_minimum_required(VERSION 3.28)
project(fo3coop VERSION 0.1.0 LANGUAGES C CXX)

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "FO3 Co-op builds for Win32 (x86) only: Fallout3.exe is a 32-bit Windows program. Use `cmake --preset win32`.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Static CRT: friends' PCs need no Visual C++ redistributable for the plugin, server or launcher.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS
                        FO3COOP_VERSION="${PROJECT_VERSION}")
add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus)

include(cmake/deps.cmake)

add_subdirectory(shared)
add_subdirectory(server)
add_subdirectory(client)
add_subdirectory(launcher)
add_subdirectory(tools/bot)

enable_testing()
add_subdirectory(tests)
