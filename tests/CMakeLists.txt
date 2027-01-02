add_executable(fo3coop_tests
  main.cpp
  test_companion.cpp
  test_integration.cpp
  test_motion.cpp
  test_protocol.cpp
  test_server_parts.cpp
  test_session_flow.cpp
  test_world_and_tracker.cpp)
target_link_libraries(fo3coop_tests PRIVATE fo3coop_server_lib fo3coop_bot_lib doctest)
add_test(NAME fo3coop_tests COMMAND fo3coop_tests)
