add_library(fo3coop_bot_lib STATIC bot.cpp companion.cpp)
target_include_directories(fo3coop_bot_lib PUBLIC .)
target_link_libraries(fo3coop_bot_lib PUBLIC fo3coop_shared)

add_executable(fo3coop-bot main.cpp)
target_link_libraries(fo3coop-bot PRIVATE fo3coop_bot_lib)
