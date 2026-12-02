add_library(fo3coop_shared STATIC
  src/compat.cpp
  src/crc32.cpp
  src/game_files.cpp
  src/log.cpp
  src/motion.cpp
  src/net_client.cpp
  src/protocol.cpp
  src/session.cpp)
target_include_directories(fo3coop_shared PUBLIC include)
target_link_libraries(fo3coop_shared PUBLIC enet PRIVATE bcrypt shell32 ole32 advapi32)
