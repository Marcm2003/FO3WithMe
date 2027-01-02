#pragma once
#include <string>

// Development only: hands the frames this game renders to the DevKit, at the game's own render
// resolution whatever the size of its window, or scaled by the GPU to another height. Hooks
// Present and Reset on the game's Direct3D 9 device on first use. Main thread only.
namespace devkit::capture {

// Two streams run at once: what the DevKit shows, and what it records or photographs.
enum class Use { View, Capture };

// Starts a capture `height` pixels high (0: as rendered), keeping the aspect ratio. `fps` limits a
// stream; with `oneShot` a single frame is written. On success `reply` is "<width> <height>
// <mapping name>"; the event "<mapping name>-ev" is signalled for every frame. On failure, why.
bool start(Use use, void* d3d9Device, const std::string& instance, int height, int fps, bool oneShot, std::string& reply);
void stop(Use use);

}  // namespace devkit::capture
