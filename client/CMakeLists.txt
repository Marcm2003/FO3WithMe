# The FOSE plugin: Data\FOSE\Plugins\fo3coop_fose.dll
add_library(fo3coop_fose SHARED
  src/clock.cpp
  src/combat.cpp
  src/deaths.cpp
  src/dev_multi.cpp
  src/devkit.cpp
  src/devkit_capture.cpp
  src/dialogue.cpp
  src/doors.cpp
  src/downed.cpp
  src/game.cpp
  src/interact.cpp
  src/leveled.cpp
  src/locks.cpp
  src/native_ui.cpp
  src/npcs.cpp
  src/overlay.cpp
  src/patch.cpp
  src/plugin.cpp
  src/props.cpp
  src/puppets.cpp
  src/quests.cpp
  src/visuals.cpp
  src/exports.def)
target_link_libraries(fo3coop_fose PRIVATE fo3coop_shared user32 gdi32 shell32 dxguid)
# The game's code is not ours: keep the plugin's own exceptions catchable alongside SEH guards.
target_compile_options(fo3coop_fose PRIVATE /EHa)
