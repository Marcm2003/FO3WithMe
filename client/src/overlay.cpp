#include "overlay.h"

#include "devkit.h"

#include <d3d9.h>
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "fo3coop/log.h"
#include "game.h"
#include "native_ui.h"
#include "patch.h"
#include "visuals.h"

namespace {

// docs/RE-NOTES.md, "Overlay, WorldToScreen & D3D9".
constexpr uintptr_t kNiDX9EndFrameVtblSlot = 0x00E29184;
constexpr uintptr_t kNiDX9EndFrameExpected = 0x0086E760;

using EndFrameFn = bool(__thiscall*)(void* renderer);
EndFrameFn gNextEndFrame = nullptr;

// Fallout 3 units: ~64 units ≈ 1 meter.
constexpr float kUnitsPerMeter = 64.0f;
constexpr float kHeadBoneLiftZ = 18.0f;        // above Bip01 Head origin (scaled by actor scale)
constexpr float kFallbackHeadOffsetZ = 120.0f; // fallback if 3D head bone not ready yet (scaled)

constexpr D3DCOLOR kColShadow = D3DCOLOR_ARGB(220, 0, 0, 0);
constexpr D3DCOLOR kColSubWhite = D3DCOLOR_ARGB(250, 245, 245, 238);

struct Palette {
  D3DCOLOR main;       // exact Fallout 3 uHUDColor / uPipboyColor
  D3DCOLOR bright;     // whitened accent for highlights & active states
  D3DCOLOR dim;        // translucent border/bracket tone
  D3DCOLOR softFill;   // subtle translucent HUD scrim
  D3DCOLOR panelFill;  // deep CRT/panel scrim
  D3DCOLOR hoverFill;  // Pip-Boy/menu selection highlight
  D3DCOLOR mutedText;  // secondary info text
};

Palette makePalette(uint8_t r, uint8_t g, uint8_t b) {
  auto mixWhite = [](uint8_t c, float t) -> uint8_t {
    const int v = static_cast<int>(c + (255.0f - static_cast<float>(c)) * t + 0.5f);
    return static_cast<uint8_t>((std::min)(255, (std::max)(0, v)));
  };
  Palette p;
  p.main = D3DCOLOR_ARGB(245, r, g, b);
  p.bright = D3DCOLOR_ARGB(255, mixWhite(r, 0.45f), mixWhite(g, 0.45f), mixWhite(b, 0.45f));
  p.dim = D3DCOLOR_ARGB(170, r, g, b);
  p.softFill = D3DCOLOR_ARGB(145, r / 18, g / 18, b / 18);
  p.panelFill = D3DCOLOR_ARGB(236, r / 22, g / 22, b / 22);
  p.hoverFill = D3DCOLOR_ARGB(72, r, g, b);
  p.mutedText = D3DCOLOR_ARGB(205, mixWhite(r, 0.15f), mixWhite(g, 0.15f), mixWhite(b, 0.15f));
  return p;
}

struct Vertex2D {
  float x, y, z, rhw;
  D3DCOLOR color;
  float u, v;
};
constexpr DWORD kFvf2D = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

std::string toUpperHud(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (unsigned char c : s) {
    if (c >= 'a' && c <= 'z')
      out.push_back(static_cast<char>(c - 'a' + 'A'));
    else
      out.push_back(static_cast<char>(c));
  }
  return out;
}

// Decodes UTF-8 into Latin-1 bytes while preserving raw Windows-1252/Latin-1 bytes from
// non-English Fallout 3 localizations (Spanish, French, German, Catalan, etc.).
std::string utf8ToLatin1(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
      out.push_back(static_cast<char>(c));
    } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xC0) == 0x80) {
      const unsigned char c2 = static_cast<unsigned char>(s[++i]);
      const uint32_t cp = ((c & 0x1Fu) << 6) | (c2 & 0x3Fu);
      out.push_back(cp < 256 ? static_cast<char>(cp) : '?');
    } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xC0) == 0x80 &&
               (static_cast<unsigned char>(s[i + 2]) & 0xC0) == 0x80) {
      i += 2;
      out.push_back('-');
    } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xC0) == 0x80 &&
               (static_cast<unsigned char>(s[i + 2]) & 0xC0) == 0x80 && (static_cast<unsigned char>(s[i + 3]) & 0xC0) == 0x80) {
      i += 3;
      out.push_back('?');
    } else {
      out.push_back(static_cast<char>(c));
    }
  }
  return out;
}

// 224-character Latin-1 bitmap font (32..255) baked via Win32 GDI into a D3D9 texture.
// Uses a clean condensed sans-serif (Bahnschrift Condensed / Arial Narrow) matching Fallout 3's
// official Monofonto / condensed HUD & Pip-Boy typography.
struct FontAtlas {
  static constexpr int kFirstChar = 32;
  static constexpr int kCharCount = 224;
  static constexpr int kCols = 16;
  static constexpr int kRows = 14;
  static constexpr int kCellW = 16;
  static constexpr int kCellH = 22;
  static constexpr int kTexW = kCols * kCellW;  // 256
  static constexpr int kTexAllocH = 512;        // >= 14 * 22 = 308

  IDirect3DDevice9* device = nullptr;
  IDirect3DTexture9* texture = nullptr;
  int advance[kCharCount] = {};
  int lineHeight = 16;

  void release() {
    if (texture) {
      texture->Release();
      texture = nullptr;
    }
    device = nullptr;
  }

  bool ensure(IDirect3DDevice9* dev) {
    if (!dev) return false;
    if (texture && device == dev) return true;
    release();

    HDC hdc = CreateCompatibleDC(nullptr);
    if (!hdc) return false;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kTexW;
    bmi.bmiHeader.biHeight = -kTexAllocH;  // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
      DeleteDC(hdc);
      return false;
    }
    std::memset(bits, 0, static_cast<size_t>(kTexW) * kTexAllocH * 4);
    HGDIOBJ oldBmp = SelectObject(hdc, bmp);

    HFONT font = CreateFontA(-16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Bahnschrift SemiCondensed");
    if (!font) {
      font = CreateFontA(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Arial Narrow");
    }
    HGDIOBJ oldFont = SelectObject(hdc, font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));

    TEXTMETRICA tm = {};
    if (GetTextMetricsA(hdc, &tm)) lineHeight = tm.tmHeight;

    for (int i = 0; i < kCharCount; ++i) {
      const wchar_t wch = static_cast<wchar_t>(kFirstChar + i);
      const int col = i % kCols;
      const int row = i / kCols;
      const int x = col * kCellW + 1;
      const int y = row * kCellH + 1;
      TextOutW(hdc, x, y, &wch, 1);
      SIZE sz = {};
      if (GetTextExtentPoint32W(hdc, &wch, 1, &sz) && sz.cx > 0)
        advance[i] = (std::min)(static_cast<int>(sz.cx), kCellW - 2);
      else
        advance[i] = 7;
    }

    IDirect3DTexture9* tex = nullptr;
    const HRESULT hr = dev->CreateTexture(kTexW, kTexAllocH, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex, nullptr);
    if (SUCCEEDED(hr) && tex) {
      D3DLOCKED_RECT locked = {};
      if (SUCCEEDED(tex->LockRect(0, &locked, nullptr, 0))) {
        const auto* src = static_cast<const uint32_t*>(bits);
        auto* dst = static_cast<uint8_t*>(locked.pBits);
        for (int y = 0; y < kTexAllocH; ++y) {
          auto* rowDst = reinterpret_cast<uint32_t*>(dst + y * locked.Pitch);
          for (int x = 0; x < kTexW; ++x) {
            const uint32_t px = src[y * kTexW + x];
            const uint32_t alpha = px & 0xFFu;
            rowDst[x] = (alpha << 24) | 0x00FFFFFFu;
          }
        }
        tex->UnlockRect(0);
        texture = tex;
        device = dev;
      } else {
        tex->Release();
      }
    }

    SelectObject(hdc, oldFont);
    DeleteObject(font);
    SelectObject(hdc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(hdc);
    return texture != nullptr;
  }

  float measure(const std::string& utf8) const {
    const std::string s = utf8ToLatin1(utf8);
    float w = 0.0f;
    for (unsigned char c : s) {
      int idx = static_cast<int>(c) - kFirstChar;
      if (idx < 0 || idx >= kCharCount) idx = 0;
      w += static_cast<float>(advance[idx]);
    }
    return w;
  }
};

struct InputState {
  float mx = -1.0f;
  float my = -1.0f;
  bool focused = false;
  bool leftDown = false;
  bool leftClicked = false;
  bool keyOPressed = false;
  bool keyGPressed = false;
  uint8_t digitPressed = 0;  // 1..8

  bool prevLeft = false;
  bool prevO = false;
  bool prevG = false;
  bool prevDigit[8] = {};

  void poll(HWND hwnd, float vpW, float vpH) {
    const bool devkit = devkit::driven();
    focused = hwnd && (devkit || GetForegroundWindow() == hwnd);
    leftClicked = false;
    keyOPressed = false;
    keyGPressed = false;
    digitPressed = 0;
    if (!focused) {
      prevLeft = prevO = prevG = false;
      std::memset(prevDigit, 0, sizeof prevDigit);
      mx = my = -1.0f;
      return;
    }

    // Prefer Fallout 3's own DirectInput menu cursor (InterfaceManager +0x38/+0x40), because
    // Windows GetCursorPos does not follow Fallout 3's in-game menu arrow.
    float cxFrac = 0, cyFrac = 0;
    if (game::readMenuCursor(cxFrac, cyFrac)) {
      mx = cxFrac * vpW;
      my = cyFrac * vpH;
    } else {
      POINT pt = {};
      if (GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
        mx = static_cast<float>(pt.x);
        my = static_cast<float>(pt.y);
      }
    }

    const bool lNow = devkit ? devkit::buttonDown(0) : (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    leftClicked = lNow && !prevLeft;
    leftDown = lNow;
    prevLeft = lNow;

    const bool oNow = devkit ? devkit::keyDown(0x18) : (GetAsyncKeyState('O') & 0x8000) != 0;
    keyOPressed = oNow && !prevO;
    prevO = oNow;

    const bool gNow = devkit ? devkit::keyDown(0x22) : (GetAsyncKeyState('G') & 0x8000) != 0;
    keyGPressed = gNow && !prevG;
    prevG = gNow;

    for (int i = 0; i < 8; ++i) {
      const bool dNow = devkit ? devkit::keyDown(static_cast<uint8_t>(2 + i)) : (GetAsyncKeyState('1' + i) & 0x8000) != 0;
      if (dNow && !prevDigit[i]) digitPressed = static_cast<uint8_t>(i + 1);
      prevDigit[i] = dNow;
    }
  }

  bool inRect(float x, float y, float w, float h) const {
    return focused && mx >= x && mx <= x + w && my >= y && my <= y + h;
  }
};

struct OverlayState {
  std::mutex mu;
  bool inWorldLive = false;
  bool showNametags = true;
  bool showDialogueBox = true;
  std::vector<Puppets::TagInfo> tags;
  Overlay::DialogueBanner dialogue;
  Overlay::PendingActions pending;
};

OverlayState gState;
FontAtlas gFont;
InputState gInput;

void drawRect(IDirect3DDevice9* dev, float x, float y, float w, float h, D3DCOLOR color) {
  Vertex2D v[4] = {
      {x, y, 0.0f, 1.0f, color, 0.0f, 0.0f},
      {x + w, y, 0.0f, 1.0f, color, 0.0f, 0.0f},
      {x, y + h, 0.0f, 1.0f, color, 0.0f, 0.0f},
      {x + w, y + h, 0.0f, 1.0f, color, 0.0f, 0.0f},
  };
  dev->SetTexture(0, nullptr);
  dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex2D));
}

// Official Fallout 3 HUD corner-bracket frame: subtle translucent scrim + thin L-brackets at
// corners + hairline top/bottom rails (no clunky thick solid rectangle).
void drawFalloutFrame(IDirect3DDevice9* dev, float x, float y, float w, float h, D3DCOLOR fill, D3DCOLOR lineCol, float corner = 10.0f) {
  const float t = 1.5f;
  const float c = (std::min)(corner, (std::min)(w * 0.35f, h * 0.45f));
  if ((fill >> 24) != 0) drawRect(dev, x, y, w, h, fill);

  // Top-left & top-right L-brackets.
  drawRect(dev, x, y, c, t, lineCol);
  drawRect(dev, x, y, t, c, lineCol);
  drawRect(dev, x + w - c, y, c, t, lineCol);
  drawRect(dev, x + w - t, y, t, c, lineCol);

  // Bottom-left & bottom-right L-brackets.
  drawRect(dev, x, y + h - t, c, t, lineCol);
  drawRect(dev, x, y + h - c, t, c, lineCol);
  drawRect(dev, x + w - c, y + h - t, c, t, lineCol);
  drawRect(dev, x + w - t, y + h - c, t, c, lineCol);
}

// Side-bracket badge (like Fallout 3's minimal target prompt / HUD tag).
void drawSideBrackets(IDirect3DDevice9* dev, float x, float y, float w, float h, D3DCOLOR fill, D3DCOLOR lineCol) {
  const float t = 1.5f;
  const float lip = 5.0f;
  if ((fill >> 24) != 0) drawRect(dev, x, y, w, h, fill);
  // Left [
  drawRect(dev, x, y, t, h, lineCol);
  drawRect(dev, x, y, lip, t, lineCol);
  drawRect(dev, x, y + h - t, lip, t, lineCol);
  // Right ]
  drawRect(dev, x + w - t, y, t, h, lineCol);
  drawRect(dev, x + w - lip, y, lip, t, lineCol);
  drawRect(dev, x + w - lip, y + h - t, lip, t, lineCol);
}

void drawDiamond(IDirect3DDevice9* dev, float cx, float cy, float r, D3DCOLOR color) {
  Vertex2D v[4] = {
      {cx, cy - r, 0.0f, 1.0f, color, 0.0f, 0.0f},
      {cx + r, cy, 0.0f, 1.0f, color, 0.0f, 0.0f},
      {cx - r, cy, 0.0f, 1.0f, color, 0.0f, 0.0f},
      {cx, cy + r, 0.0f, 1.0f, color, 0.0f, 0.0f},
  };
  dev->SetTexture(0, nullptr);
  dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vertex2D));
}

void drawTextRaw(IDirect3DDevice9* dev, float x, float y, const std::string& utf8, D3DCOLOR color) {
  if (!gFont.texture || utf8.empty()) return;
  const std::string text = utf8ToLatin1(utf8);
  std::vector<Vertex2D> verts;
  verts.reserve(text.size() * 6);
  float cx = std::floor(x);
  const float cy = std::floor(y);

  for (unsigned char c : text) {
    int idx = static_cast<int>(c) - FontAtlas::kFirstChar;
    if (idx < 0 || idx >= FontAtlas::kCharCount) idx = 0;
    const int col = idx % FontAtlas::kCols;
    const int row = idx / FontAtlas::kCols;
    const float adv = static_cast<float>(gFont.advance[idx]);

    if (idx > 0) {
      const float px = static_cast<float>(col * FontAtlas::kCellW + 1);
      const float py = static_cast<float>(row * FontAtlas::kCellH + 1);
      const float cw = adv + 1.0f;
      const float ch = static_cast<float>(FontAtlas::kCellH - 2);
      const float u0 = px / static_cast<float>(FontAtlas::kTexW);
      const float v0 = py / static_cast<float>(FontAtlas::kTexAllocH);
      const float u1 = (px + cw) / static_cast<float>(FontAtlas::kTexW);
      const float v1 = (py + ch) / static_cast<float>(FontAtlas::kTexAllocH);

      const Vertex2D tl{cx - 0.5f, cy - 0.5f, 0.0f, 1.0f, color, u0, v0};
      const Vertex2D tr{cx + cw - 0.5f, cy - 0.5f, 0.0f, 1.0f, color, u1, v0};
      const Vertex2D bl{cx - 0.5f, cy + ch - 0.5f, 0.0f, 1.0f, color, u0, v1};
      const Vertex2D br{cx + cw - 0.5f, cy + ch - 0.5f, 0.0f, 1.0f, color, u1, v1};
      verts.push_back(tl);
      verts.push_back(tr);
      verts.push_back(bl);
      verts.push_back(tr);
      verts.push_back(br);
      verts.push_back(bl);
    }
    cx += adv;
  }

  if (verts.empty()) return;
  dev->SetTexture(0, gFont.texture);
  dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(verts.size() / 3), verts.data(), sizeof(Vertex2D));
}

void drawText(IDirect3DDevice9* dev, float x, float y, const std::string& text, D3DCOLOR color) {
  drawTextRaw(dev, x + 1.0f, y + 1.0f, text, kColShadow);
  drawTextRaw(dev, x, y, text, color);
}

std::vector<std::string> wrapLines(const std::string& text, float maxWidth) {
  std::vector<std::string> lines;
  std::string cur;
  size_t i = 0;
  while (i < text.size()) {
    while (i < text.size() && text[i] == ' ') ++i;
    if (i >= text.size()) break;
    size_t j = i;
    while (j < text.size() && text[j] != ' ' && text[j] != '\n') ++j;
    const std::string word = text.substr(i, j - i);
    const std::string cand = cur.empty() ? word : (cur + " " + word);
    if (!cur.empty() && gFont.measure(cand) > maxWidth) {
      lines.push_back(cur);
      cur = word;
    } else {
      cur = cand;
    }
    if (j < text.size() && text[j] == '\n') {
      lines.push_back(cur);
      cur.clear();
      ++j;
    }
    i = j;
  }
  if (!cur.empty()) lines.push_back(cur);
  if (lines.empty()) lines.push_back("");
  return lines;
}

void renderOverlay(IDirect3DDevice9* dev) {
  // NiDX9Renderer::Do_EndFrame also fires for off-screen render targets (HDR/bloom/glow buffers).
  // Only draw on the main full-resolution backbuffer.
  IDirect3DSurface9* rt = nullptr;
  IDirect3DSurface9* bb = nullptr;
  D3DSURFACE_DESC bbDesc = {};
  const bool onBackBuffer = SUCCEEDED(dev->GetRenderTarget(0, &rt)) &&
                            SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) && rt && rt == bb &&
                            SUCCEEDED(bb->GetDesc(&bbDesc));
  if (rt) rt->Release();
  if (bb) bb->Release();
  if (!onBackBuffer) return;

  D3DVIEWPORT9 vp = {};
  if (FAILED(dev->GetViewport(&vp)) || vp.Width < 100 || vp.Height < 100) return;
  if (vp.Width != bbDesc.Width || vp.Height != bbDesc.Height) return;

  bool inWorldLive = false;
  bool showNametags = true;
  bool showDialogueBox = true;
  std::vector<Puppets::TagInfo> tags;
  Overlay::DialogueBanner dialogue;
  {
    std::lock_guard<std::mutex> lock(gState.mu);
    inWorldLive = gState.inWorldLive;
    showNametags = gState.showNametags;
    showDialogueBox = gState.showDialogueBox;
    tags = gState.tags;
    dialogue = gState.dialogue;
  }

  float compXFrac = 0, compYFrac = 0, compWFrac = 0, compHFrac = 0;
  const bool hudVisible = inWorldLive && game::readHudCompassRect(compXFrac, compYFrac, compWFrac, compHFrac);
  const bool pipBoyOpen = inWorldLive && game::isPipBoyOpen();

  float dispXFrac = 0, dispYFrac = 0, dispWFrac = 0, dispHFrac = 0;
  const Visuals::Status vs = Visuals::status();
  const bool displayMenuOpen = vs.reshadeLoaded && game::readDisplayMenuRect(dispXFrac, dispYFrac, dispWFrac, dispHFrac);

  const bool anythingToDraw = displayMenuOpen || (inWorldLive && (!tags.empty() || dialogue.active));
  if (!anythingToDraw) return;
  if (!gFont.ensure(dev)) return;

  const float W = static_cast<float>(vp.Width);
  const float H = static_cast<float>(vp.Height);

  D3DDEVICE_CREATION_PARAMETERS cp = {};
  HWND gameHwnd = SUCCEEDED(dev->GetCreationParameters(&cp)) ? cp.hFocusWindow : nullptr;
  if (displayMenuOpen) gInput.poll(gameHwnd, W, H);

  uint8_t hr = 26, hg = 255, hb = 128;
  game::readHudColorRgb(hr, hg, hb);
  const Palette hud = makePalette(hr, hg, hb);

  IDirect3DStateBlock9* saved = nullptr;
  if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &saved)) || !saved) return;
  saved->Capture();

  dev->SetVertexShader(nullptr);
  dev->SetPixelShader(nullptr);
  dev->SetFVF(kFvf2D);
  dev->SetRenderState(D3DRS_ZENABLE, FALSE);
  dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
  dev->SetRenderState(D3DRS_LIGHTING, FALSE);
  dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
  dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
  dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
  dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
  dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
  dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
  dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
  dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
  dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0Fu);
  dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
  dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
  dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
  dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
  dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
  dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
  dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
  dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
  dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
  dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
  dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
  dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
  dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);

  // 1. Official-style 3D nametag anchored directly above each teammate's live Bip01 Head bone.
  if (hudVisible && showNametags) {
    static bool loggedFirstTag = false;
    for (const auto& tag : tags) {
      if (!tag.samePlace) continue;
      // Read Bip01 Head right here in Do_EndFrame (after the engine updated all bone transforms
      // for the frame being presented) so there is zero 1-frame motion lag.
      float liveHead[3] = {0.0f, 0.0f, 0.0f};
      const bool hasLiveHead = (tag.refId != 0) && game::readRefHeadPos(game::findRef(tag.refId), liveHead);
      const float sc = tag.scale > 0.2f ? tag.scale : 1.0f;
      float anchor[3];
      if (hasLiveHead) {
        anchor[0] = liveHead[0];
        anchor[1] = liveHead[1];
        anchor[2] = liveHead[2] + kHeadBoneLiftZ * sc;
      } else if (tag.hasHeadPos) {
        anchor[0] = tag.headPos[0];
        anchor[1] = tag.headPos[1];
        anchor[2] = tag.headPos[2] + kHeadBoneLiftZ * sc;
      } else {
        anchor[0] = tag.worldPos[0];
        anchor[1] = tag.worldPos[1];
        anchor[2] = tag.worldPos[2] + kFallbackHeadOffsetZ * sc;
      }

      float nx = 0, ny = 0;
      if (!game::worldToScreen(anchor, nx, ny)) continue;
      if (!loggedFirstTag) {
        loggedFirstTag = true;
        LOG_INFO("nametag anchor: %s liveHead=%d cachedHead=%d scale=%.2f anchor=(%.1f,%.1f,%.1f) feetZ=%.1f screen=(%.3f,%.3f)",
                 tag.name.c_str(), hasLiveHead ? 1 : 0, tag.hasHeadPos ? 1 : 0, sc, anchor[0], anchor[1], anchor[2], tag.worldPos[2], nx,
                 ny);
      }

      const float sx = nx * W;
      const float sy = (1.0f - ny) * H;
      if (sx < 12.0f || sx > W - 12.0f || sy < 12.0f || sy > H - 12.0f) continue;

      char label[96];
      const int meters = static_cast<int>(tag.distance / kUnitsPerMeter + 0.5f);
      std::snprintf(label, sizeof label, "%s  %dM", toUpperHud(tag.name).c_str(), meters);
      const std::string line1(label);
      const std::string line2 = tag.talkingTo.empty() ? std::string{} : ("TALKING: " + toUpperHud(tag.talkingTo));

      const float w1 = gFont.measure(line1);
      const float w2 = line2.empty() ? 0.0f : gFont.measure(line2);
      const float boxW = (std::max)(w1, w2) + 16.0f;
      const float boxH = line2.empty() ? 22.0f : 38.0f;
      const float bx = sx - boxW * 0.5f;
      const float by = sy - boxH - 7.0f;

      const D3DCOLOR pipCol = tag.pillColor != 0
                                  ? D3DCOLOR_ARGB(255, (tag.pillColor >> 16) & 0xFFu, (tag.pillColor >> 8) & 0xFFu, tag.pillColor & 0xFFu)
                                  : hud.main;
      const D3DCOLOR brkCol = tag.pillColor != 0
                                  ? D3DCOLOR_ARGB(185, (tag.pillColor >> 16) & 0xFFu, (tag.pillColor >> 8) & 0xFFu, tag.pillColor & 0xFFu)
                                  : hud.dim;
      drawSideBrackets(dev, bx, by, boxW, boxH, hud.softFill, brkCol);
      drawText(dev, sx - w1 * 0.5f, by + 2.0f, line1, hud.main);
      if (!line2.empty()) drawText(dev, sx - w2 * 0.5f, by + 19.0f, line2, hud.bright);

      // Tiny official-style anchor pip pointing cleanly down at the head (in player's pill color).
      drawDiamond(dev, sx, by + boxH + 4.0f, 3.0f, kColShadow);
      drawDiamond(dev, sx, by + boxH + 4.0f, 2.2f, pipCol);
    }
  }

  // 2. Teammate compass pill is rendered natively via HUDMainMenu's `compass_npc_icon` (NativeUI).

  // 3. Fallback D3D9 dialogue subtitle box (only used if NativeUI hud_dialogue.xml is absent).
  if (!NativeUI::hasNativeDialogue() && inWorldLive && showDialogueBox && dialogue.active && !pipBoyOpen && !displayMenuOpen) {
    const float panelW = (std::min)(600.0f, W - 96.0f);
    const float maxTextW = panelW - 28.0f;

    struct RenderRow {
      std::string text;
      D3DCOLOR color;
    };
    std::vector<RenderRow> rows;
    const size_t start = dialogue.lines.size() > 4 ? dialogue.lines.size() - 4 : 0;
    for (size_t i = start; i < dialogue.lines.size(); ++i) {
      const auto& ln = dialogue.lines[i];
      const std::string prefix = ln.isPlayer ? ("> " + toUpperHud(ln.speaker) + ": ") : (toUpperHud(ln.speaker) + ": ");
      const D3DCOLOR col = ln.isPlayer ? hud.bright : kColSubWhite;
      for (auto& wrapped : wrapLines(prefix + ln.text, maxTextW)) {
        rows.push_back({std::move(wrapped), col});
      }
    }
    if (rows.size() > 5) rows.erase(rows.begin(), rows.begin() + static_cast<ptrdiff_t>(rows.size() - 5));

    const float headerH = 24.0f;
    const float rowH = 19.0f;
    const float panelH = headerH + (rows.empty() ? rowH : static_cast<float>(rows.size()) * rowH) + 12.0f;
    const float px = (W - panelW) * 0.5f;
    const float py = H - panelH - 84.0f;

    drawFalloutFrame(dev, px, py, panelW, panelH, hud.softFill, hud.dim, 12.0f);
    const std::string header = toUpperHud(dialogue.playerName) + "  -  " + toUpperHud(dialogue.npcName.empty() ? "NPC" : dialogue.npcName);
    drawText(dev, px + 14.0f, py + 4.0f, header, hud.main);
    drawRect(dev, px + 12.0f, py + headerH, panelW - 24.0f, 1.0f, hud.dim);

    float ry = py + headerH + 5.0f;
    if (rows.empty()) {
      drawText(dev, px + 14.0f, ry, "IN CONVERSATION...", hud.mutedText);
    } else {
      for (const auto& r : rows) {
        drawText(dev, px + 14.0f, ry, r.text, r.color);
        ry += rowH;
      }
    }
  }

  // 4. Pip-Boy DATA -> Online tab is rendered natively on the 3D Pip-Boy CRT (NativeUI).

  // 5. Integrated Remaster Graphics toggle inside Settings -> Display (only when ReShade is loaded).
  if (displayMenuOpen) {
    const float optX = dispXFrac * W;
    const float optY = dispYFrac * H;
    const float optW = (std::max)(360.0f, dispWFrac * W);
    const float optH = dispHFrac * H;

    const float boxW = (std::max)(420.0f, optW);
    const float boxH = 54.0f;
    const float boxX = (std::max)(24.0f, (std::min)(W - boxW - 24.0f, optX));
    float boxY = optY + optH + 10.0f;
    if (boxY + boxH > H - 20.0f) boxY = H - boxH - 20.0f;

    const bool rowHover = gInput.inRect(boxX, boxY, boxW, boxH);
    if ((rowHover && gInput.leftClicked) || gInput.keyGPressed) {
      std::lock_guard<std::mutex> lock(gState.mu);
      gState.pending.toggleVisuals = true;
      gState.pending.gameHwnd = gameHwnd;
    }

    drawFalloutFrame(dev, boxX, boxY, boxW, boxH, rowHover ? hud.hoverFill : hud.panelFill, rowHover ? hud.bright : hud.dim, 10.0f);
    drawText(dev, boxX + 14.0f, boxY + 8.0f, "REMASTER GRAPHICS (SSGI + REFLECTIONS)  [G]", rowHover ? hud.bright : hud.main);
    drawText(dev, boxX + 14.0f, boxY + 28.0f, toUpperHud(vs.detail), hud.mutedText);

    const std::string stLbl = vs.enabled ? "[ ON ]" : "[ OFF ]";
    const float stW = gFont.measure(stLbl);
    drawText(dev, boxX + boxW - stW - 14.0f, boxY + 8.0f, stLbl, vs.enabled ? hud.bright : hud.mutedText);
  }

  saved->Apply();
  saved->Release();
}

void renderGuarded(void* renderer) {
  __try {
    if (!renderer) return;
    auto* dev = *reinterpret_cast<IDirect3DDevice9* const*>(reinterpret_cast<uintptr_t>(renderer) + 0x288);
    if (dev) renderOverlay(dev);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

bool __fastcall onEndFrame(void* renderer, void* /*edx*/) {
  renderGuarded(renderer);
  return gNextEndFrame(renderer);
}

}  // namespace

bool Overlay::install() {
  if (gNextEndFrame) return true;
  gNextEndFrame = reinterpret_cast<EndFrameFn>(
      patch::hookVtable(kNiDX9EndFrameVtblSlot, reinterpret_cast<void*>(&onEndFrame), kNiDX9EndFrameExpected, "overlay-endframe"));
  return gNextEndFrame != nullptr;
}

void Overlay::shutdown() {
  std::lock_guard<std::mutex> lock(gState.mu);
  gState.inWorldLive = false;
  gState.tags.clear();
  gState.dialogue = {};
  gState.pending = {};
  gFont.release();
}

void Overlay::update(bool inWorldLive, bool showNametags, bool showDialogueBox, std::vector<Puppets::TagInfo> tags,
                     DialogueBanner dialogue) {
  std::lock_guard<std::mutex> lock(gState.mu);
  gState.inWorldLive = inWorldLive;
  gState.showNametags = showNametags;
  gState.showDialogueBox = showDialogueBox;
  gState.tags = std::move(tags);
  gState.dialogue = std::move(dialogue);
}

Overlay::PendingActions Overlay::consumeActions() {
  std::lock_guard<std::mutex> lock(gState.mu);
  const PendingActions a = gState.pending;
  gState.pending = {};
  return a;
}
