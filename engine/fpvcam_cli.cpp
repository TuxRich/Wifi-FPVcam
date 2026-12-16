// fpvcam_cli: the radio engine from a console, to check the adapter, the USB link and the decoders without the
// tray app or the virtual camera. It talks to fpvcam_engine.dll through the same C API the app uses.
//
//   fpvcam_cli info                              the adapter as libusb sees it
//   fpvcam_cli channels                          the standard channels
//   fpvcam_cli scan [analog|hdz|both] [-s SECS]  scan (default both), then watch the best signal
//   fpvcam_cli watch MHZ [analog|hdz] [-s SECS]  watch one frequency (default analog) whether or not anything is there
//   fpvcam_cli test RATE SECS                    USB stream test: RATE 1 = 40 MS/s, 2 = 20 MS/s
// Options: --bmp FILE   save the last whole picture received as a BMP when done
//          --antennas 1|2|best    --gain DB|auto    --comb    --no-usb3    -v
// Status JSON goes to stderr once a second. Ctrl+C stops.
//
// SPDX-License-Identifier: GPL-2.0-only
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "fpvcam_engine.h"

namespace {

std::atomic<bool> g_stop{false};
std::mutex g_pic_m;
std::vector<uint8_t> g_pic, g_whole;  // the picture as its strips arrive; the last whole one
int g_w = 0, g_h = 0, g_whole_w = 0, g_whole_h = 0;
std::atomic<uint64_t> g_pictures{0};

void FPV_CALL on_frame(void *, const fpv_frame *f) {
  std::lock_guard<std::mutex> l(g_pic_m);
  const size_t rowb = static_cast<size_t>(f->width) * 4;
  if (g_w != f->width || g_h != f->height) {
    g_w = f->width, g_h = f->height;
    g_pic.assign(rowb * f->height, 0);
  }
  std::memcpy(g_pic.data() + f->y0 * rowb, f->data + f->y0 * rowb, (f->y1 - f->y0) * rowb);
  if (f->y1 < f->height) return;
  g_whole = g_pic;
  g_whole_w = g_w, g_whole_h = g_h;
  g_pictures++;
}

std::string text_of(int (FPV_CALL *fn)(char *, int)) {
  std::string s(1 << 16, '\0');
  int n = fn(s.data(), static_cast<int>(s.size()));
  if (n >= static_cast<int>(s.size())) {
    s.assign(static_cast<size_t>(n) + 1, '\0');
    n = fn(s.data(), static_cast<int>(s.size()));
  }
  s.resize(static_cast<size_t>(n < 0 ? 0 : n));
  return s;
}

bool save_bmp(const std::string &path) {
  std::lock_guard<std::mutex> l(g_pic_m);
  if (g_whole.empty()) return false;
  FILE *f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  const uint32_t w = g_whole_w, h = g_whole_h, bytes = w * h * 4;
#pragma pack(push, 1)
  struct {
    uint16_t type = 0x4d42;
    uint32_t size, reserved = 0, offset = 54;
    uint32_t hdr = 40;
    int32_t width, height;  // (negative height: line 0 first)
    uint16_t planes = 1, bpp = 32;
    uint32_t compression = 0, image, xppm = 2835, yppm = 2835, used = 0, important = 0;
  } hd;
#pragma pack(pop)
  hd.size = 54 + bytes;
  hd.width = static_cast<int32_t>(w);
  hd.height = -static_cast<int32_t>(h);
  hd.image = bytes;
  std::fwrite(&hd, 1, sizeof hd, f);
  std::vector<uint8_t> row(w * 4);
  for (uint32_t y = 0; y < h; y++) {
    const uint8_t *s = g_whole.data() + static_cast<size_t>(y) * w * 4;
    for (uint32_t x = 0; x < w; x++) {  // R G B X -> B G R X
      row[x * 4] = s[x * 4 + 2], row[x * 4 + 1] = s[x * 4 + 1], row[x * 4 + 2] = s[x * 4], row[x * 4 + 3] = 0xff;
    }
    std::fwrite(row.data(), 1, row.size(), f);
  }
  std::fclose(f);
  return true;
}

int usage() {
  std::fprintf(stderr,
               "usage: fpvcam_cli info | channels | scan [analog|hdz|both] | watch MHZ [analog|hdz] | test RATE SECS\n"
               "       [-s SECONDS] [--bmp FILE] [--antennas 1|2|best] [--gain DB|auto] [--comb] [--no-usb3] [-v]\n");
  return 2;
}

// The adapter comes up at USB 2 after a plug: ask it to switch and wait for it to come back.
void to_usb3() {
  char text[256];
  const int r = fpv_request_usb3(text, sizeof text);
  std::fprintf(stderr, "usb3: %s\n", text);
  if (r != FPV_USB3_REQUESTED) return;
  for (int i = 0; i < 50 && !g_stop; i++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    fpv_adapter a{};
    if (i >= 5 && fpv_find_adapter(&a) == 1) {
      std::fprintf(stderr, "usb3: adapter back at USB %s\n", a.superspeed ? "3" : "2");
      return;
    }
  }
  std::fprintf(stderr, "usb3: the adapter did not come back\n");
}

}  // namespace

int main(int argc, char **argv) {
  if (argc < 2) return usage();
  const std::string mode = argv[1];
  int systems = FPV_SYSTEMS_BOTH, kind = FPV_KIND_ANALOG, rate = 1, diversity = FPV_DIVERSITY_ONE;
  double mhz = 5769, secs = -1, test_secs = 20, gain = FPV_GAIN_AUTO;
  bool comb = false, usb3 = true, debug = false;
  std::string bmp;
  int i = 2;
  const auto is_hdz = [](const std::string &v) { return v == "hdz" || v == "hdzero"; };
  if (mode == "scan") {
    if (i < argc && argv[i][0] != '-') {
      const std::string v = argv[i++];
      systems = v == "analog" ? FPV_SYSTEMS_ANALOG : is_hdz(v) ? FPV_SYSTEMS_HDZERO : FPV_SYSTEMS_BOTH;
    }
  } else if (mode == "watch") {
    if (i >= argc) return usage();
    mhz = std::atof(argv[i++]);
    if (i < argc && argv[i][0] != '-') kind = is_hdz(argv[i++]) ? FPV_KIND_HDZERO : FPV_KIND_ANALOG;
  } else if (mode == "test") {
    if (i + 1 >= argc) return usage();
    rate = std::atoi(argv[i++]);
    test_secs = std::atof(argv[i++]);
  } else if (mode != "info" && mode != "channels") {
    return usage();
  }
  for (; i < argc; i++) {
    const std::string k = argv[i];
    if (k == "-s" && i + 1 < argc) secs = std::atof(argv[++i]);
    else if (k == "--bmp" && i + 1 < argc) bmp = argv[++i];
    else if (k == "--gain" && i + 1 < argc) gain = std::string(argv[++i]) == "auto" ? FPV_GAIN_AUTO : std::atof(argv[i]);
    else if (k == "--antennas" && i + 1 < argc) {
      const std::string v = argv[++i];
      diversity = v == "best" ? FPV_DIVERSITY_BEST : v == "2" ? FPV_DIVERSITY_COMBINE : FPV_DIVERSITY_ONE;
    } else if (k == "--comb") comb = true;
    else if (k == "--no-usb3") usb3 = false;
    else if (k == "-v") debug = true;
    else return usage();
  }

  std::signal(SIGINT, [](int) { g_stop = true; });
  std::signal(SIGTERM, [](int) { g_stop = true; });

  if (mode == "channels") {
    std::printf("%s\n", text_of(fpv_channels_json).c_str());
    return 0;
  }
  if (mode == "info") {
    fpv_adapter a{};
    const int r = fpv_find_adapter(&a);
    if (r == 1)
      std::printf("adapter %04x:%04x on bus %d port %s, USB %s\n", a.vid, a.pid, a.bus, a.port,
                  a.superspeed ? "3" : "2");
    else
      std::printf(r == 0 ? "no supported adapter found\n" : "libusb failed: %s\n", text_of(fpv_last_error).c_str());
    return r == 1 ? 0 : 1;
  }

  // (kepyur's log lines go to stderr by themselves: no log callback here)
  int rc = fpv_init(on_frame, nullptr, nullptr);
  if (rc != FPV_OK) {
    std::fprintf(stderr, "init failed (%d): %s\n", rc, text_of(fpv_last_error).c_str());
    return 1;
  }
  fpv_set_log_debug(debug);
  if (usb3) to_usb3();
  rc = fpv_open();
  if (rc != FPV_OK) {
    std::fprintf(stderr, "open failed (%d): %s\n", rc, text_of(fpv_last_error).c_str());
    fpv_shutdown();
    return 1;
  }
  std::fprintf(stderr, "open: USB %s\n", fpv_is_superspeed() ? "3" : "2");
  fpv_set_diversity(diversity);
  fpv_set_gain(gain);
  fpv_set_comb(comb);
  if (mode == "scan") fpv_scan(systems, 0, FPV_KIND_ANALOG);
  else if (mode == "watch") fpv_watch(mhz * 1e6, kind);
  else fpv_stream_test(rate, test_secs);

  const auto t0 = std::chrono::steady_clock::now();
  bool listed = false;
  for (int tick = 1; !g_stop; tick++) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (secs >= 0 && el > secs) break;
    if (tick % 10) continue;
    const std::string st = text_of(fpv_status_json);
    std::fprintf(stderr, "%s\n", st.c_str());
    if (mode == "test" && (st.find("\"done\":true") != std::string::npos || el > test_secs + 30)) break;
    if (mode == "scan" && !listed && st.find("\"mode\":\"scan\"") == std::string::npos) {
      std::printf("found: %s\n", text_of(fpv_pilots_json).c_str());
      std::fflush(stdout);
      listed = true;
    }
  }
  if (mode == "scan" && !listed) std::printf("found: %s\n", text_of(fpv_pilots_json).c_str());
  std::fprintf(stderr, "pictures: %llu\n", static_cast<unsigned long long>(g_pictures.load()));
  if (!bmp.empty())
    std::fprintf(stderr, save_bmp(bmp) ? "saved %s\n" : "no picture to save to %s\n", bmp.c_str());
  fpv_close();
  fpv_shutdown();
  return 0;
}
