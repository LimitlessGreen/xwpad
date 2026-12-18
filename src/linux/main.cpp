// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// xwpad for Linux: controllers on a Realtek Wi-Fi adapter (devourer) as native gamepads.
//
// Commands arrive one per line through the FIFO /run/xwpad/command or the diagnostics port, see
// docs/usage.md. Status files: /run/xwpad/<id>.connected ("slot name") while connected,
// <id>.battery ("level kind name"), and /run/xwpad/pairing while pairing mode is active.
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include "../core/diag.h"
#include "gamepad.h"

namespace {

const std::string RUN_DIR = "/run/xwpad";
const char* const NAMES_FILE = "/etc/xwpad/names.conf";

// Requests from signal handlers and command threads, executed by the main and gamepad threads.
std::atomic<bool> stop{false}, motors{false}, pair{false}, unpair{false}, off{false};
std::atomic<int> new_channel{0}, csa_channel{0};
std::atomic<bool> ie_pending{false};
std::mutex request_mu;
std::string off_id;  // guarded by request_mu
int ie_request[9];   // guarded by request_mu

// Writes a status file atomically.
void write_status(const std::string& path, const std::string& line) {
  mkdir(RUN_DIR.c_str(), 0755);
  const std::string tmp = path + ".tmp";
  {
    std::ofstream f(tmp);
    f << line << '\n';
  }
  rename(tmp.c_str(), path.c_str());
}

struct LinuxPlatform : Platform {
  std::unique_ptr<Gamepad> gamepad(const Identity& who) override {
    return make_uinput_gamepad(who);
  }

  std::unique_ptr<AudioSource> audio(const Identity& who) override { return make_fifo_audio(who); }

  void battery(const Identity& who, const Battery* b) override {
    const std::string path = RUN_DIR + "/" + who.id + ".battery";
    if (!b) {
      unlink(path.c_str());
      return;
    }
    const char* kind = b->rechargeable ? "rechargeable" : "disposable";
    write_status(path, std::to_string(b->level) + " " + kind + " " + who.name);
  }

  void link(const Identity& who, int slot, bool up) override {
    const std::string path = RUN_DIR + "/" + who.id + ".connected";
    if (up)
      write_status(path, std::to_string(slot) + " " + who.name);
    else
      unlink(path.c_str());
  }

  std::string name_for(const Identity& who) override {  // one "a1b2 Black" per line
    std::ifstream f(NAMES_FILE);
    std::string line, id, name;
    while (std::getline(f, line)) {
      std::istringstream s(line);
      if (s >> id && id == who.id && std::getline(s >> std::ws, name)) return name;
    }
    return "";
  }
};

void run_command(const std::string& line) {
  std::istringstream s(line);
  std::string cmd, arg;
  s >> cmd >> arg;
  if (cmd == "pair") {
    (arg == "off" ? unpair : pair) = true;
  } else if (cmd == "off") {
    {
      std::lock_guard<std::mutex> l(request_mu);
      off_id = arg;
    }
    off = true;
  } else if (cmd == "motor-test") {
    motors = true;
  } else if (cmd == "test-tone") {
    Headset::tone_requests++;
  } else if (cmd == "channel") {
    new_channel = atoi(arg.c_str());
  } else if (cmd == "csa") {
    csa_channel = atoi(arg.c_str());
  } else if (cmd == "ie") {  // nine hex values or "-", e.g. ie - - - 99 - - - - -
    std::lock_guard<std::mutex> l(request_mu);
    std::istringstream values(line);
    std::string v;
    values >> v;
    for (int& b : ie_request)
      b = (values >> v && v != "-") ? (int)strtol(v.c_str(), nullptr, 16) : -1;
    ie_pending = true;
  } else if (!cmd.empty()) {
    say("unknown command: %s", cmd.c_str());
  }
}

void read_commands() {
  const std::string path = RUN_DIR + "/command";
  mkdir(RUN_DIR.c_str(), 0755);
  unlink(path.c_str());
  if (mkfifo(path.c_str(), 0622) || chmod(path.c_str(), 0622)) {  // anyone may write, only we read
    perror(path.c_str());
    return;
  }
  // Open for writing as well, otherwise read() returns EOF whenever a writer closes. Plain read()
  // instead of stdio, because a thread blocked in fgets() would hold the stream lock at exit.
  const int fd = open(path.c_str(), O_RDWR | O_CLOEXEC);
  if (fd < 0) {
    perror(path.c_str());
    return;
  }
  std::string line;
  char b[128];
  ssize_t n;
  while (!stop && (n = read(fd, b, sizeof b)) > 0) {
    for (ssize_t i = 0; i < n; i++) {
      if (b[i] == '\n') {
        run_command(line);
        line.clear();
      } else if (line.size() < 256) {
        line += b[i];
      }
    }
  }
}

void remove_stale_status_files() {
  DIR* d = opendir(RUN_DIR.c_str());
  if (!d) return;
  while (dirent* e = readdir(d)) {
    const std::string n = e->d_name;
    if (n.ends_with(".connected") || n.ends_with(".battery") || n.ends_with(".format") ||
        n == "pairing")
      unlink((RUN_DIR + "/" + n).c_str());
  }
  closedir(d);
}

void gamepad_loop(Hub& hub) {
  while (!stop) {
    if (motors.exchange(false)) hub.motor_test(stop);
    if (off.exchange(false)) {
      std::string id;
      {
        std::lock_guard<std::mutex> l(request_mu);
        id.swap(off_id);
      }
      hub.power_off(id);
    }
    hub.tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(4));
  }
}

void radio_loop(Radio& radio, Hub& hub) {
  const std::string pairing_file = RUN_DIR + "/pairing";
  bool was_pairing = false;
  while (!stop) {
    radio.pump();
    if (pair.exchange(false)) hub.pair();
    if (unpair.exchange(false)) hub.pair(false);
    if (int c = new_channel.exchange(0)) radio.set_channel((uint8_t)c);
    if (int c = csa_channel.exchange(0)) radio.announce_channel((uint8_t)c, 5);
    radio.csa_tick();
    if (ie_pending.exchange(false)) {
      int v[9];
      {
        std::lock_guard<std::mutex> l(request_mu);
        memcpy(v, ie_request, sizeof v);
      }
      radio.set_ie(v);
    }
    hub.housekeeping();
    if (radio.pairing() != was_pairing) {
      was_pairing = radio.pairing();
      if (was_pairing)
        write_status(pairing_file, "1");
      else
        unlink(pairing_file.c_str());
    }
  }
  unlink(pairing_file.c_str());
}

uint16_t env_hex(const char* name, uint16_t fallback) {
  const char* e = getenv(name);
  return e ? (uint16_t)strtoul(e, nullptr, 16) : fallback;
}

int usage(FILE* out) {
  fprintf(out,
          "Usage: xwpad [-c CHANNEL] [-p] [-v] [-l FILE]\n"
          "  -c CHANNEL  radio channel (default: choose the quietest of 48, 36, 40, 44)\n"
          "  -p          start in pairing mode\n"
          "  -v          print statistics\n"
          "  -l FILE     write a log of all radio frames\n"
          "  -h          show this help\n");
  return out == stdout ? 0 : 2;
}

}  // namespace

int main(int argc, char** argv) {
  int channel = 0;
  bool start_pairing = false;
  for (int o; (o = getopt(argc, argv, "c:pvl:h")) != -1;) {
    switch (o) {
      case 'c': channel = atoi(optarg); break;
      case 'p': start_pairing = true; break;
      case 'v': g_verbose = true; break;
      case 'l':
        if (!(g_log = fopen(optarg, "w"))) {
          perror(optarg);
          return 2;
        }
        break;
      case 'h': return usage(stdout);
      default: return usage(stderr);
    }
  }
  for (int s : {SIGINT, SIGTERM}) signal(s, [](int) { stop = true; });

  remove_stale_status_files();
  std::thread(read_commands).detach();

  static LinuxPlatform platform;
  static Radio radio;
  static Hub hub(radio, platform);
  radio.on_frame = [](const uint8_t* d, size_t n) { hub.on_frame(d, n); };
  radio.on_report = [](Tx& t, bool lost, unsigned retries) { t.to->report(t, lost, retries); };
  if (!radio.open(env_hex("XWPAD_VID", 0x0b05), env_hex("XWPAD_PID", 0x17d2), (uint8_t)channel,
                  start_pairing))
    _exit(1);

  static Diag diag(radio, hub);
  diag.on_command = run_command;
  diag.start();

  std::thread gamepads([] { gamepad_loop(hub); });
  radio_loop(radio, hub);
  gamepads.join();
  diag.stop();
  radio.close();
  for (auto& c : hub.all)
    if (c->used) c->shutdown();
  if (g_verbose) print_counts();
  fflush(stdout);
  fflush(stderr);
  if (g_log) fflush(g_log);
  _exit(0);  // the command thread may still be blocked in read()
}
