add_library(fo3coop_server_lib STATIC
  src/enet_server.cpp
  src/event_log.cpp
  src/ownership.cpp
  src/player_store.cpp
  src/server_core.cpp)
target_include_directories(fo3coop_server_lib PUBLIC src)
target_link_libraries(fo3coop_server_lib PUBLIC fo3coop_shared)

add_executable(fo3coop-server src/main.cpp)
target_link_libraries(fo3coop-server PRIVATE fo3coop_server_lib)
