#include "view.h"

#include <algorithm>

namespace dk {

LiveView::~LiveView() { drop(); }

void LiveView::drop() {
  if (view_) view_->Release();
  if (texture_) texture_->Release();
  view_ = nullptr;
  texture_ = nullptr;
  source_.reset();
  last_ = 0;
}

void LiveView::ask(Instance& i, int height, int fps) {
  asked_ = height;
  askedFps_ = fps;
  retryAt_ = GetTickCount64() + 2000;  // no answer, or a refusal while the game starts
  reply_ = std::make_shared<std::string>();
  i.pipe.send("view " + std::to_string(height) + " " + std::to_string(fps), [reply = reply_](bool ok, const std::string& text) {
    if (ok) *reply = text;
  });
}

void LiveView::update(Instance& i, int height, bool fast, ID3D11Device* device, ID3D11DeviceContext* context) {
  const ULONGLONG now = GetTickCount64();
  if (pid_ != i.gamePid) {  // another game
    drop();
    pid_ = i.gamePid;
    asked_ = 0;
    *reply_ = "";
  }
  if (!i.live()) {
    asked_ = 0;
    return;  // the last picture stays
  }
  // In steps, so dragging a divider does not ask for a new size at every pixel.
  const int want = std::clamp((height + 89) / 90 * 90, 180, std::max(180, i.config.height & ~1));
  if (want != wanted_) wanted_ = want, wantedSince_ = now;
  const int fps = fast ? 240 : 60;  // at most: the game's own rate is the limit
  if (!asked_ || (!source_ && now > retryAt_) || (now - wantedSince_ > 250 && want != asked_) || fps != askedFps_) ask(i, want, fps);

  if (!reply_->empty()) {
    auto next = std::make_unique<Frames>();
    std::string why;
    if (next->open(*reply_, why)) {
      source_ = std::move(next);
      last_ = 0;
    }
    reply_->clear();
  }
  if (!source_) return;
  const int64_t newest = source_->header()->written;
  if (newest == last_) return;
  if (!texture_ || width_ != source_->width || height_ != source_->height) {
    if (view_) view_->Release();
    if (texture_) texture_->Release();
    view_ = nullptr, texture_ = nullptr;
    width_ = source_->width, height_ = source_->height;
    const D3D11_TEXTURE2D_DESC d{width_, height_, 1, 1, DXGI_FORMAT_B8G8R8X8_UNORM, {1, 0}, D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, 0};
    if (FAILED(device->CreateTexture2D(&d, nullptr, &texture_)) || FAILED(device->CreateShaderResourceView(texture_, nullptr, &view_))) return drop();
  }
  D3D11_MAPPED_SUBRESOURCE m{};
  if (FAILED(context->Map(texture_, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
  const uint8_t* from = source_->pixels(newest);
  for (uint32_t y = 0; y < height_; ++y) memcpy(static_cast<uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch, from + static_cast<size_t>(y) * source_->stride, static_cast<size_t>(width_) * 4);
  context->Unmap(texture_, 0);
  last_ = newest;
  ++shown_;
}

}  // namespace dk
