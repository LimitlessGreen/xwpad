// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Virtual Xbox 360 gamepad based on ViGEmBus (the driver must be installed). XInput has no trigger
// motors.
#include "platform_win.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <windows.h>
#include <ViGEm/Client.h>
#include "../core/util.h"

namespace {
const struct {
  uint16_t bit, xusb;
} KEYS[] = {{2, XUSB_GAMEPAD_START},
            {3, XUSB_GAMEPAD_BACK},
            {4, XUSB_GAMEPAD_A},
            {5, XUSB_GAMEPAD_B},
            {6, XUSB_GAMEPAD_X},
            {7, XUSB_GAMEPAD_Y},
            {8, XUSB_GAMEPAD_DPAD_UP},
            {9, XUSB_GAMEPAD_DPAD_DOWN},
            {10, XUSB_GAMEPAD_DPAD_LEFT},
            {11, XUSB_GAMEPAD_DPAD_RIGHT},
            {12, XUSB_GAMEPAD_LEFT_SHOULDER},
            {13, XUSB_GAMEPAD_RIGHT_SHOULDER},
            {14, XUSB_GAMEPAD_LEFT_THUMB},
            {15, XUSB_GAMEPAD_RIGHT_THUMB}};

PVIGEM_CLIENT client() {  // one bus connection shared by all gamepads
  static std::mutex mu;
  static PVIGEM_CLIENT c = nullptr;
  std::lock_guard<std::mutex> l(mu);
  if (!c) {
    PVIGEM_CLIENT n = vigem_alloc();
    if (!n) return nullptr;
    VIGEM_ERROR e = vigem_connect(n);
    if (!VIGEM_SUCCESS(e)) {
      say("cannot reach ViGEmBus (error 0x%x), is the driver installed?", (unsigned)e);
      vigem_free(n);
      return nullptr;
    }
    c = n;
  }
  return c;
}

class VigemGamepad : public Gamepad {
 public:
  VigemGamepad(PVIGEM_CLIENT c, PVIGEM_TARGET t) : cl(c), tg(t) {}

  ~VigemGamepad() override {
    vigem_target_x360_unregister_notification(tg);
    vigem_target_remove(cl, tg);
    vigem_target_free(tg);
  }

  bool start() {
    if (!VIGEM_SUCCESS(vigem_target_add(cl, tg))) return false;
    return VIGEM_SUCCESS(
        vigem_target_x360_register_notification(cl, tg, &VigemGamepad::notify, this));
  }

  void state(const PadState& s) override {
    std::lock_guard<std::mutex> l(mu);
    uint16_t b = 0;
    for (auto& k : KEYS)
      if (s.buttons >> k.bit & 1) b |= k.xusb;
    r.wButtons = b | (r.wButtons & XUSB_GAMEPAD_GUIDE);
    r.bLeftTrigger = (BYTE)(s.lt >> 2);
    r.bRightTrigger = (BYTE)(s.rt >> 2);  // GIP 0..1023, XInput 0..255
    r.sThumbLX = (SHORT)s.lx;
    r.sThumbLY = (SHORT)s.ly;
    r.sThumbRX = (SHORT)s.rx;
    r.sThumbRY = (SHORT)s.ry;  // both: up = positive
    vigem_target_x360_update(cl, tg, r);
  }

  void guide(bool on) override {
    std::lock_guard<std::mutex> l(mu);
    r.wButtons = on ? r.wButtons | XUSB_GAMEPAD_GUIDE : r.wButtons & ~XUSB_GAMEPAD_GUIDE;
    vigem_target_x360_update(cl, tg, r);
  }

  void poll(const std::function<void(uint16_t, uint16_t)>& rumble) override {
    uint32_t v = motors.load();
    uint16_t s = (v >> 8 & 0xff) * 257, w = (v & 0xff) * 257;
    auto t = Clk::now();
    if ((s != ps || w != pw) && t - last >= std::chrono::milliseconds(10)) {
      rumble(s, w);
      ps = s;
      pw = w;
      last = t;
    }
  }

 private:
  static VOID CALLBACK notify(PVIGEM_CLIENT, PVIGEM_TARGET, UCHAR large, UCHAR small, UCHAR,
                              LPVOID me) {
    static_cast<VigemGamepad*>(me)->motors = (uint32_t)large << 8 | small;
  }

  PVIGEM_CLIENT cl;
  PVIGEM_TARGET tg;
  std::mutex mu;
  XUSB_REPORT r{};
  std::atomic<uint32_t> motors{0};
  uint16_t ps = 0, pw = 0;
  Clk::time_point last;
};
}  // namespace

std::unique_ptr<Gamepad> make_vigem_gamepad(const Identity&) {
  PVIGEM_CLIENT c = client();
  if (!c) return nullptr;
  PVIGEM_TARGET t = vigem_target_x360_alloc();
  if (!t) return nullptr;
  auto g = std::make_unique<VigemGamepad>(c, t);
  if (!g->start()) {
    say("ViGEm: cannot create the gamepad");
    return nullptr;
  }
  return g;
}
