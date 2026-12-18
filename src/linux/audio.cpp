// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Audio source based on a FIFO: /run/xwpad/<id> (data) and /run/xwpad/<id>.format (rate, channels,
// name). xwpad-audio turns it into a PipeWire device.
#include "gamepad.h"
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
class FifoAudio : public AudioSource {
 public:
  explicit FifoAudio(const Identity& w) : path("/run/xwpad/" + w.id), name(w.name) {
    mkdir("/run/xwpad", 0755);
    if (mkfifo(path.c_str(), 0666) && errno != EEXIST) {
      perror(path.c_str());
      return;
    }
    chmod(path.c_str(), 0666);
    fd = open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0)
      fcntl(fd, F_SETPIPE_SZ, 65536);  // drained every 8 ms, so this adds no latency; if it is too
                                       // small, stereo loses data
  }

  ~FifoAudio() override {
    stop();
    if (fd >= 0) close(fd);
  }

  void start(int rate, int ch) override {
    std::string t = path + ".tmp";
    if (FILE* o = fopen(t.c_str(), "w")) {
      fprintf(o, "%d %d %s\n", rate, ch, name.c_str());
      fclose(o);
      rename(t.c_str(), (path + ".format").c_str());
    }
  }

  void stop() override { unlink((path + ".format").c_str()); }

  size_t read(uint8_t* b, size_t n) override {
    ssize_t k = fd < 0 ? 0 : ::read(fd, b, n);
    return k > 0 ? k : 0;
  }

 private:
  std::string path, name;
  int fd = -1;
};
}  // namespace

std::unique_ptr<AudioSource> make_fifo_audio(const Identity& who) {
  return std::make_unique<FifoAudio>(who);
}
