// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Virtual gamepad based on uinput. The controller ID is stored in phys (xwpad/<id>) because uinput
// cannot set a serial number (uniq).
#include "gamepad.h"
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <fcntl.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {
using Clk = std::chrono::steady_clock;

const struct {
  uint16_t bit, key;
} KEYS[] = {{2, BTN_START}, {3, BTN_SELECT}, {4, BTN_A},   {5, BTN_B},       {6, BTN_X},
            {7, BTN_Y},     {12, BTN_TL},    {13, BTN_TR}, {14, BTN_THUMBL}, {15, BTN_THUMBR}};

class UinputGamepad : public Gamepad {
 public:
  explicit UinputGamepad(int f) : fd(f) {}

  ~UinputGamepad() override {
    ioctl(fd, UI_DEV_DESTROY);
    close(fd);
  }

  static int create(const Identity& who) {
    int fd = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    for (int t : {EV_KEY, EV_ABS, EV_FF}) ioctl(fd, UI_SET_EVBIT, t);
    for (auto& k : KEYS) ioctl(fd, UI_SET_KEYBIT, k.key);
    ioctl(fd, UI_SET_KEYBIT, BTN_MODE);
    ioctl(fd, UI_SET_KEYBIT, KEY_RECORD);
    ioctl(fd, UI_SET_FFBIT, FF_RUMBLE);
    auto ax = [fd](int c, int lo, int hi, int fz, int fl) {
      struct uinput_abs_setup a {};
      a.code = c;
      a.absinfo.minimum = lo;
      a.absinfo.maximum = hi;
      a.absinfo.fuzz = fz;
      a.absinfo.flat = fl;
      ioctl(fd, UI_SET_ABSBIT, c);
      ioctl(fd, UI_ABS_SETUP, &a);
    };
    for (int c : {ABS_X, ABS_Y, ABS_RX, ABS_RY}) ax(c, -32768, 32767, 16, 128);
    ax(ABS_Z, 0, 1023, 0, 0);
    ax(ABS_RZ, 0, 1023, 0, 0);
    ax(ABS_HAT0X, -1, 1, 0, 0);
    ax(ABS_HAT0Y, -1, 1, 0, 0);

    struct uinput_setup u {};

    u.id.bustype = BUS_USB;
    u.id.vendor = 0x045e;
    u.id.product = 0x02ea;
    u.id.version = 0x0301;
    u.ff_effects_max = 16;
    strcpy(u.name, "Microsoft Xbox One S pad");  // same name as the kernel's xpad driver: games use
                                                 // it to pick the right mapping
    ioctl(fd, UI_SET_PHYS, ("xwpad/" + who.id).c_str());
    if (ioctl(fd, UI_DEV_SETUP, &u) || ioctl(fd, UI_DEV_CREATE)) {
      close(fd);
      return -1;
    }
    return fd;
  }

  void state(const PadState& s) override {
    std::lock_guard<std::mutex> l(mu);
    auto b = s.buttons;
    for (auto& k : KEYS) ev(EV_KEY, k.key, b >> k.bit & 1);
    ev(EV_KEY, KEY_RECORD, s.share);
    ev(EV_ABS, ABS_HAT0X, (b >> 11 & 1) - (b >> 10 & 1));
    ev(EV_ABS, ABS_HAT0Y, (b >> 9 & 1) - (b >> 8 & 1));
    ev(EV_ABS, ABS_Z, s.lt);
    ev(EV_ABS, ABS_RZ, s.rt);
    ev(EV_ABS, ABS_X, s.lx);
    ev(EV_ABS, ABS_Y, ~s.ly);
    ev(EV_ABS, ABS_RX, s.rx);
    ev(EV_ABS, ABS_RY, ~s.ry);
    ev(EV_SYN, SYN_REPORT, 0);
  }

  void guide(bool on) override {
    std::lock_guard<std::mutex> l(mu);
    ev(EV_KEY, BTN_MODE, on);
    ev(EV_SYN, SYN_REPORT, 0);
  }

  void poll(const std::function<void(uint16_t, uint16_t)>& rumble) override {
    struct input_event e;
    while (read(fd, &e, sizeof e) == (ssize_t)sizeof e) {
      if (e.type == EV_UINPUT && e.code == UI_FF_UPLOAD) {
        struct uinput_ff_upload u {};

        u.request_id = e.value;
        ioctl(fd, UI_BEGIN_FF_UPLOAD, &u);
        if (u.effect.type == FF_RUMBLE) {
          Effect& x = fx[u.effect.id];
          x.s = u.effect.u.rumble.strong_magnitude;
          x.w = u.effect.u.rumble.weak_magnitude;
          x.len = u.effect.replay.length;
          u.retval = 0;
        } else
          u.retval = -EINVAL;
        ioctl(fd, UI_END_FF_UPLOAD, &u);
      } else if (e.type == EV_UINPUT && e.code == UI_FF_ERASE) {
        struct uinput_ff_erase u {};

        u.request_id = e.value;
        ioctl(fd, UI_BEGIN_FF_ERASE, &u);
        fx.erase(u.effect_id);
        u.retval = 0;
        ioctl(fd, UI_END_FF_ERASE, &u);
      } else if (e.type == EV_FF) {
        auto i = fx.find(e.code);
        if (i != fx.end()) {
          i->second.on = e.value > 0;
          i->second.end =
              Clk::now() + std::chrono::milliseconds(i->second.len * (e.value > 0 ? e.value : 1));
        }
      }
    }
    uint32_t s = 0, w = 0;
    auto t = Clk::now();
    for (auto& k : fx) {
      Effect& x = k.second;
      if (x.on && x.len && t >= x.end) x.on = false;
      if (x.on) {
        s += x.s;
        w += x.w;
      }
    }
    if (s > 65535) s = 65535;
    if (w > 65535) w = 65535;
    if ((s != ps || w != pw) && t - last >= std::chrono::milliseconds(10)) {
      rumble(s, w);
      ps = s;
      pw = w;
      last = t;
    }
  }

 private:
  struct Effect {
    uint16_t s = 0, w = 0, len = 0;
    bool on = false;
    Clk::time_point end;
  };

  int fd;
  std::mutex mu;
  std::map<int, Effect> fx;
  uint32_t ps = 0, pw = 0;
  Clk::time_point last;

  void ev(uint16_t t, uint16_t c, int v) {
    struct input_event e {};

    e.type = t;
    e.code = c;
    e.value = v;
    if (write(fd, &e, sizeof e) < 0) {
    }
  }
};
}  // namespace

std::unique_ptr<Gamepad> make_uinput_gamepad(const Identity& who) {
  int fd = UinputGamepad::create(who);
  if (fd < 0) {
    perror("uinput");
    return nullptr;
  }
  return std::make_unique<UinputGamepad>(fd);
}
