# Third-party code, pinned by version and SHA-256. Fetched at configure time into the build tree.
include(FetchContent)

# SOURCE_SUBDIR points at a folder that does not exist so FetchContent only downloads: we build
# ENet ourselves (its own CMakeLists targets CMake 2.x) and doctest is a single header.
FetchContent_Declare(enet
  URL https://github.com/lsalzman/enet/archive/refs/tags/v1.3.18.tar.gz
  URL_HASH SHA256=28603c895f9ed24a846478180ee72c7376b39b4bb1287b73877e5eae7d96b0dd
  SOURCE_SUBDIR _download_only
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(doctest
  URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.tar.gz
  URL_HASH SHA256=632ed2c05a7f53fa961381497bf8069093f0d6628c5f26286161fbd32a560186
  SOURCE_SUBDIR _download_only
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(enet doctest)

add_library(enet STATIC
  ${enet_SOURCE_DIR}/callbacks.c
  ${enet_SOURCE_DIR}/compress.c
  ${enet_SOURCE_DIR}/host.c
  ${enet_SOURCE_DIR}/list.c
  ${enet_SOURCE_DIR}/packet.c
  ${enet_SOURCE_DIR}/peer.c
  ${enet_SOURCE_DIR}/protocol.c
  ${enet_SOURCE_DIR}/win32.c)
target_include_directories(enet SYSTEM PUBLIC ${enet_SOURCE_DIR}/include)
target_compile_definitions(enet PRIVATE _WINSOCK_DEPRECATED_NO_WARNINGS)
target_compile_options(enet PRIVATE /W0)
target_link_libraries(enet PUBLIC ws2_32 winmm)

add_library(doctest INTERFACE)
target_include_directories(doctest SYSTEM INTERFACE ${doctest_SOURCE_DIR})
