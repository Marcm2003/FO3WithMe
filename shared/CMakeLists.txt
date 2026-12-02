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
if(WIN32)
  target_link_libraries(fo3coop_shared PUBLIC enet PRIVATE bcrypt shell32 ole32 advapi32)
else()
  find_package(Threads REQUIRED)
  target_link_libraries(fo3coop_shared PUBLIC enet PRIVATE Threads::Threads)
endif()
