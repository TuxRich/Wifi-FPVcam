// FPVCam pixel helpers shared by the tray app and the camera: RGB to BT.709 limited-range YUV, a text card drawn
// with GDI as an NV12 picture, and NV12 to YUY2.
// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fpvcam {

// BT.709, 16-235 / 16-240 (what the camera's media types declare).
inline uint8_t y709(int r, int g, int b) { return static_cast<uint8_t>(((47 * r + 157 * g + 16 * b + 128) >> 8) + 16); }
inline uint8_t u709(int r, int g, int b) { return static_cast<uint8_t>(((-26 * r - 87 * g + 112 * b + 128) >> 8) + 128); }
inline uint8_t v709(int r, int g, int b) { return static_cast<uint8_t>(((112 * r - 102 * g - 10 * b + 128) >> 8) + 128); }

// 4 bytes a pixel in memory order B, G, R, X (a GDI DIB) or R, G, B, X (kepyur's frames), w x h with even sizes,
// to NV12 of the same size. stride: bytes a source line.
inline void bgrx_to_nv12(const uint8_t *src, int stride, int w, int h, uint8_t *nv12, bool rgb_order) {
  const int ri = rgb_order ? 0 : 2, bi = rgb_order ? 2 : 0;
  uint8_t *yp = nv12, *uv = nv12 + static_cast<size_t>(w) * h;
  for (int y = 0; y < h; y++) {
    const uint8_t *s = src + static_cast<size_t>(y) * stride;
    for (int x = 0; x < w; x++) yp[static_cast<size_t>(y) * w + x] = y709(s[x * 4 + ri], s[x * 4 + 1], s[x * 4 + bi]);
  }
  for (int y = 0; y < h; y += 2) {
    const uint8_t *s0 = src + static_cast<size_t>(y) * stride, *s1 = s0 + stride;
    uint8_t *d = uv + static_cast<size_t>(y / 2) * w;
    for (int x = 0; x < w; x += 2) {
      const int r = (s0[x * 4 + ri] + s0[x * 4 + 4 + ri] + s1[x * 4 + ri] + s1[x * 4 + 4 + ri] + 2) >> 2;
      const int g = (s0[x * 4 + 1] + s0[x * 4 + 5] + s1[x * 4 + 1] + s1[x * 4 + 5] + 2) >> 2;
      const int b = (s0[x * 4 + bi] + s0[x * 4 + 4 + bi] + s1[x * 4 + bi] + s1[x * 4 + 4 + bi] + 2) >> 2;
      d[x] = u709(r, g, b);
      d[x + 1] = v709(r, g, b);
    }
  }
}

// NV12 (w x h, packed: Y then UV) into a YUY2 buffer with the given pitch.
inline void nv12_to_yuy2(const uint8_t *nv12, int w, int h, uint8_t *dst, long pitch) {
  const uint8_t *yp = nv12, *uv = nv12 + static_cast<size_t>(w) * h;
  for (int y = 0; y < h; y++) {
    const uint8_t *ys = yp + static_cast<size_t>(y) * w, *cs = uv + static_cast<size_t>(y / 2) * w;
    uint8_t *d = dst + static_cast<ptrdiff_t>(y) * pitch;
    for (int x = 0; x < w; x += 2) {
      d[x * 2] = ys[x];
      d[x * 2 + 1] = cs[x];
      d[x * 2 + 2] = ys[x + 1];
      d[x * 2 + 3] = cs[x + 1];
    }
  }
}

// A dark card with up to two lines of text, centred, as NV12 (w x h). GDI into a memory bitmap: it needs no desktop,
// so it works inside a service too.
inline void draw_card_nv12(uint8_t *nv12, int w, int h, const wchar_t *title, const wchar_t *detail) {
  BITMAPINFO bi{};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = w;
  bi.bmiHeader.biHeight = -h;  // line 0 first
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void *bits = nullptr;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bmp = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
  if (!bmp || !bits) {  // no GDI: plain dark grey
    if (bmp) DeleteObject(bmp);
    if (dc) DeleteDC(dc);
    std::memset(nv12, 32, static_cast<size_t>(w) * h);
    std::memset(nv12 + static_cast<size_t>(w) * h, 128, static_cast<size_t>(w) * h / 2);
    return;
  }
  HGDIOBJ old_bmp = SelectObject(dc, bmp);
  RECT all{0, 0, w, h};
  HBRUSH bg = CreateSolidBrush(RGB(18, 20, 24));
  FillRect(dc, &all, bg);
  DeleteObject(bg);
  SetBkMode(dc, TRANSPARENT);
  const auto text = [&](const wchar_t *s, int px, int weight, COLORREF colour, int top) {
    if (!s || !*s) return;
    HFONT f = CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                          CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ old = SelectObject(dc, f);
    SetTextColor(dc, colour);
    RECT r{w / 16, top, w - w / 16, top + px * 2};
    DrawTextW(dc, s, -1, &r, DT_CENTER | DT_SINGLELINE | DT_TOP | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
    DeleteObject(f);
  };
  text(title, h / 12, FW_SEMIBOLD, RGB(235, 238, 242), h / 2 - h / 10);
  text(detail, h / 22, FW_NORMAL, RGB(150, 158, 170), h / 2 + h / 40);
  GdiFlush();
  bgrx_to_nv12(static_cast<const uint8_t *>(bits), w * 4, w, h, nv12, false);
  SelectObject(dc, old_bmp);
  DeleteObject(bmp);
  DeleteDC(dc);
}

}  // namespace fpvcam
