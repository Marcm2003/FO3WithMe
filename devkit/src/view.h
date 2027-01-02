#pragma once
#include <d3d11.h>

#include <memory>

#include "frames.h"
#include "instance.h"

namespace dk {

// What a game is showing, as a texture. The game sends its own picture, scaled to the size asked
// for (client/src/devkit_capture.cpp): where its window is, or whether it is minimized, is no matter.
class LiveView {
 public:
  ~LiveView();
  // Once per frame. `height`: pixels on screen. `fast`: it is being played.
  void update(Instance& i, int height, bool fast, ID3D11Device* device, ID3D11DeviceContext* context);
  ID3D11ShaderResourceView* texture() const { return view_; }  // null until the first picture
  uint32_t frames() const { return shown_; }

 private:
  void ask(Instance& i, int height, int fps);
  void drop();
  // Answers from the pipe may arrive after this view is gone.
  std::shared_ptr<std::string> reply_ = std::make_shared<std::string>();
  std::unique_ptr<Frames> source_;
  ID3D11Texture2D* texture_ = nullptr;
  ID3D11ShaderResourceView* view_ = nullptr;
  uint32_t width_ = 0, height_ = 0, shown_ = 0;
  int64_t last_ = 0;
  int asked_ = 0, askedFps_ = 0, wanted_ = 0;
  ULONGLONG wantedSince_ = 0, retryAt_ = 0;
  DWORD pid_ = 0;
};

}  // namespace dk
