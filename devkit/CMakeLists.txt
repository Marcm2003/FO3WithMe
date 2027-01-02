# FO3WithMe DevKit: several game windows played, tested and recorded from one app (docs/DEVKIT.md).
# A development tool: not part of the player release.
add_library(imgui STATIC
  third_party/imgui/imgui.cpp
  third_party/imgui/imgui_draw.cpp
  third_party/imgui/imgui_tables.cpp
  third_party/imgui/imgui_widgets.cpp
  third_party/imgui/backends/imgui_impl_dx11.cpp
  third_party/imgui/backends/imgui_impl_win32.cpp)
target_include_directories(imgui SYSTEM PUBLIC third_party/imgui third_party/imgui/backends)
target_compile_options(imgui PRIVATE /W0)
target_link_libraries(imgui PUBLIC d3d11 dxgi d3dcompiler dwmapi)

add_executable(FO3WithMe-DevKit WIN32
  src/main.cpp
  src/app.cpp
  src/audio.cpp
  src/capture.cpp
  src/input.cpp
  src/instance.cpp
  src/logs.cpp
  src/scenarios.cpp
  src/ui.cpp
  src/view.cpp
  src/devkit.rc)
target_link_libraries(FO3WithMe-DevKit PRIVATE imgui fo3coop_shared user32 gdi32 shell32 ole32 dwmapi
  mf mfplat mfreadwrite mfuuid windowscodecs mmdevapi winmm)
target_link_options(FO3WithMe-DevKit PRIVATE /LARGEADDRESSAWARE)
add_custom_command(TARGET FO3WithMe-DevKit POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/scenarios.txt" "$<TARGET_FILE_DIR:FO3WithMe-DevKit>/devkit-scenarios.txt")

# Stands in for Fallout 3 with the plugin's real DevKit code: FO3WithMe-DevKit --mock.
add_executable(devkit-mock-game WIN32
  mock/mock_game.cpp
  ${CMAKE_SOURCE_DIR}/client/src/dev_multi.cpp
  ${CMAKE_SOURCE_DIR}/client/src/devkit.cpp
  ${CMAKE_SOURCE_DIR}/client/src/devkit_capture.cpp)
target_include_directories(devkit-mock-game PRIVATE ${CMAKE_SOURCE_DIR}/client/src)
target_link_libraries(devkit-mock-game PRIVATE fo3coop_shared user32 gdi32 d3d9 dinput8 dxguid winmm)
