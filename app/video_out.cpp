// SPDX-License-Identifier: GPL-2.0-only
#include "video_out.h"

#include <algorithm>
#include <cstring>

#include "../common/pixels.h"

namespace fpvcam {
namespace {

constexpr int kW = static_cast<int>(kBusWidth), kH = static_cast<int>(kBusHeight);

// One axis of a bilinear scale: for each output position, the first of the two source positions it lies between
// and the weight (of 256) of the second.
struct Axis {
  std::vector<int> at;
  std::vector<int> weight;
  void make(int src, int dst) {
    at.resize(static_cast<size_t>(dst));
    weight.resize(static_cast<size_t>(dst));
    for (int o = 0; o < dst; o++) {
      double f = (o + 0.5) * src / dst - 0.5;
      f = std::clamp(f, 0.0, static_cast<double>(src - 1));
      int i = static_cast<int>(f);
      int w = static_cast<int>((f - i) * 256 + 0.5);
      if (i >= src - 1) {  // the last source position: all of it, none of a next one
        i = std::max(0, src - 2);
        w = src > 1 ? 256 : 0;
      }
      at[static_cast<size_t>(o)] = i;
      weight[static_cast<size_t>(o)] = w;
    }
  }
};

// src (sw x sh, one byte a sample) to dw x dh samples written `step` bytes apart (2: into one half of an
// interleaved UV plane). Each source line is scaled across once; output lines are blends of two of those.
void scale_plane(const uint8_t *src, int sw, int sh, uint8_t *dst, int dw, int dh, ptrdiff_t dst_stride, int step,
                 std::vector<uint8_t> &row0, std::vector<uint8_t> &row1) {
  Axis ax, ay;
  ax.make(sw, dw);
  ay.make(sh, dh);
  row0.resize(static_cast<size_t>(dw));
  row1.resize(static_cast<size_t>(dw));
  const auto across = [&](int line, uint8_t *out) {
    const uint8_t *s = src + static_cast<size_t>(std::min(line, sh - 1)) * sw;
    if (sw == 1) {
      memset(out, s[0], static_cast<size_t>(dw));
      return;
    }
    for (int x = 0; x < dw; x++) {
      const int i = ax.at[static_cast<size_t>(x)], w = ax.weight[static_cast<size_t>(x)];
      out[x] = static_cast<uint8_t>((s[i] * (256 - w) + s[i + 1] * w + 128) >> 8);
    }
  };
  uint8_t *r0 = row0.data(), *r1 = row1.data();
  int have0 = -1, have1 = -1;  // which source lines r0 and r1 hold
  for (int y = 0; y < dh; y++) {
    const int line = ay.at[static_cast<size_t>(y)], w = ay.weight[static_cast<size_t>(y)];
    if (have0 != line) {
      if (have1 == line) {
        std::swap(r0, r1);
        std::swap(have0, have1);
      } else {
        across(line, r0);
        have0 = line;
      }
    }
    if (have1 != line + 1) {
      across(line + 1, r1);
      have1 = line + 1;
    }
    uint8_t *d = dst + y * dst_stride;
    if (step == 1) {
      for (int x = 0; x < dw; x++) d[x] = static_cast<uint8_t>((r0[x] * (256 - w) + r1[x] * w + 128) >> 8);
    } else {
      for (int x = 0; x < dw; x++) d[x * step] = static_cast<uint8_t>((r0[x] * (256 - w) + r1[x] * w + 128) >> 8);
    }
  }
}

}  // namespace

void VideoOut::start() {
  if (thread_.joinable()) return;
  {
    std::lock_guard<std::mutex> l(lock_);
    quit_ = false;
  }
  thread_ = std::thread([this] { run(); });
}

void VideoOut::stop() {
  if (!thread_.joinable()) return;
  {
    std::lock_guard<std::mutex> l(lock_);
    quit_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

void VideoOut::on_frame(const fpv_frame *f) {
  if (!f || !f->data || f->width < 16 || f->height < 16 || f->width > 4096 || f->height > 4096) return;
  if (f->y1 != f->height) return;  // a strip of a picture that is not finished yet
  if (!in_use_) return;            // nobody is looking: no copy either
  {
    std::lock_guard<std::mutex> l(lock_);
    pending_.assign(f->data, f->data + static_cast<size_t>(f->width) * f->height * 4);
    pending_w_ = f->width;
    pending_h_ = f->height;
    pending_an_ = f->aspect_num > 0 ? f->aspect_num : 4;
    pending_ad_ = f->aspect_den > 0 ? f->aspect_den : 3;
    have_pending_ = true;
  }
  wake_.notify_one();
}

void VideoOut::set_card(const std::wstring &title, const std::wstring &detail) {
  std::lock_guard<std::mutex> l(lock_);
  if (title == card_title_ && detail == card_detail_) return;
  card_title_ = title;
  card_detail_ = detail;
  card_changed_ = true;
}

// One RGBX picture into nv12_: 720 lines high, as wide as its shape says, centred.
void VideoOut::convert(const std::vector<uint8_t> &rgbx, int w, int h, int an, int ad) {
  const size_t stride = static_cast<size_t>(w) * 4;  // of the picture as it came
  w &= ~1;
  h &= ~1;
  const int cw = w / 2, ch = h / 2;
  y_.resize(static_cast<size_t>(w) * h);
  u_.resize(static_cast<size_t>(cw) * ch);
  v_.resize(static_cast<size_t>(cw) * ch);
  for (int y = 0; y < h; y++) {
    const uint8_t *s = rgbx.data() + static_cast<size_t>(y) * stride;
    uint8_t *d = y_.data() + static_cast<size_t>(y) * w;
    for (int x = 0; x < w; x++) d[x] = y709(s[x * 4], s[x * 4 + 1], s[x * 4 + 2]);
  }
  for (int y = 0; y < ch; y++) {
    const uint8_t *s0 = rgbx.data() + static_cast<size_t>(y) * 2 * stride, *s1 = s0 + stride;
    uint8_t *du = u_.data() + static_cast<size_t>(y) * cw, *dv = v_.data() + static_cast<size_t>(y) * cw;
    for (int x = 0; x < cw; x++) {
      const uint8_t *a = s0 + x * 8, *b = s1 + x * 8;
      const int r = (a[0] + a[4] + b[0] + b[4] + 2) >> 2, g = (a[1] + a[5] + b[1] + b[5] + 2) >> 2,
                bl = (a[2] + a[6] + b[2] + b[6] + 2) >> 2;
      du[x] = u709(r, g, bl);
      dv[x] = v709(r, g, bl);
    }
  }
  int inner = static_cast<int>(static_cast<long long>(kH) * an / ad) & ~1;
  inner = std::clamp(inner, 16, kW);
  if (inner != inner_w_) {  // another shape (or the card was shown): black all over first
    memset(nv12_.data(), 16, static_cast<size_t>(kW) * kH);
    memset(nv12_.data() + static_cast<size_t>(kW) * kH, 128, static_cast<size_t>(kW) * kH / 2);
    inner_w_ = inner;
  }
  const int x0 = ((kW - inner) / 2) & ~1;
  scale_plane(y_.data(), w, h, nv12_.data() + x0, inner, kH, kW, 1, row0_, row1_);
  uint8_t *uv = nv12_.data() + static_cast<size_t>(kW) * kH + x0;
  scale_plane(u_.data(), cw, ch, uv, inner / 2, kH / 2, kW, 2, row0_, row1_);
  scale_plane(v_.data(), cw, ch, uv + 1, inner / 2, kH / 2, kW, 2, row0_, row1_);
}

void VideoOut::run() {
  SetThreadDescription(GetCurrentThread(), L"FPVCam video out");
  nv12_.assign(kBusFrameBytes, 0);
  card_.assign(kBusFrameBytes, 0);
  std::vector<uint8_t> picture;
  ULONGLONG bus_tried = 0, last_live = 0, last_card = 0, fps_from = GetTickCount64();
  unsigned fps_count = 0;

  for (;;) {
    int w = 0, h = 0, an = 4, ad = 3;
    bool have = false, redraw_card = false;
    std::wstring title, detail;
    {
      std::unique_lock<std::mutex> l(lock_);
      wake_.wait_for(l, std::chrono::milliseconds(100), [&] { return quit_ || have_pending_; });
      if (quit_) break;
      if (have_pending_) {
        picture.swap(pending_);
        w = pending_w_, h = pending_h_, an = pending_an_, ad = pending_ad_;
        have_pending_ = false;
        have = true;
      }
      if (card_changed_) {
        title = card_title_;
        detail = card_detail_;
        card_changed_ = false;
        redraw_card = true;
      }
    }
    const ULONGLONG now = GetTickCount64();
    // The camera's side makes the bus when a program first opens the camera; until then there is nothing to do.
    if (!bus_.is_open() && now - bus_tried >= 500) {
      bus_tried = now;
      bus_.open();
    }
    in_use_ = bus_.is_open() && bus_.reader_alive(2000);
    if (redraw_card) draw_card_nv12(card_.data(), kW, kH, title.c_str(), detail.c_str());
    if (now - fps_from >= 1000) {
      fps_ = fps_count * 1000.0 / static_cast<double>(now - fps_from);
      fps_from = now;
      fps_count = 0;
    }
    if (!bus_.is_open()) continue;

    if (have && static_cast<size_t>(w) * h * 4 <= picture.size()) {
      convert(picture, w, h, an, ad);
      bus_.publish(nv12_.data(), kBusLive);
      last_live = now;
      fps_count++;
    } else if (now - last_live > 400 && (redraw_card || now - last_card >= 200)) {
      // No video for a while: the card, five times a second (also what keeps the camera from showing its own
      // "start the app" card while nobody reads it and on_frame takes no copies).
      bus_.publish(card_.data(), 0);
      last_card = now;
      inner_w_ = -1;
    }
  }
  bus_.close();
  in_use_ = false;
}

}  // namespace fpvcam
