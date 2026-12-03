add_executable(fo3coop src/main.cpp)
target_link_libraries(fo3coop PRIVATE fo3coop_shared version bcrypt)

add_executable(FO3WithMe-Launcher WIN32 src/gui_main.cpp resources/app.rc)
target_link_libraries(FO3WithMe-Launcher PRIVATE fo3coop_shared comctl32 comdlg32 dwmapi ole32 shell32 ws2_32 iphlpapi)

add_custom_command(TARGET fo3coop POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_SOURCE_DIR}/assets/menus"
          "$<TARGET_FILE_DIR:fo3coop>/assets/menus"
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_SOURCE_DIR}/assets/textures"
          "$<TARGET_FILE_DIR:fo3coop>/assets/textures"
  COMMENT "Staging FO3WithMe runtime menus and textures next to fo3coop.exe"
)
