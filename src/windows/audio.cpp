// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Audio source: WASAPI loopback of an output device. Windows cannot create a new output device
// without a driver, so an existing one is captured, for example a virtual cable that games use as
// their output. Selected in %ProgramData%\xwpad\audio.conf: "a1b2 CABLE Input" (part of the device
// name) or "* ..." for all; default device otherwise.
#include "platform_win.h"
#include <atomic>
#include <deque>
#include <mutex>
#include <thread>
#include <initguid.h>
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include "../core/util.h"

namespace {
template <class T>
struct Com {
  T* p = nullptr;

  ~Com() {
    if (p) p->Release();
  }

  T** operator&() { return &p; }

  T* operator->() { return p; }

  explicit operator bool() const { return p; }
};

std::wstring widen(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring w(n ? n - 1 : 0, L'\0');
  if (n) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
  return w;
}

bool find_device(IMMDeviceEnumerator* en, const std::wstring& part, IMMDevice** out) {
  if (part.empty()) return SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, out));
  Com<IMMDeviceCollection> all;
  UINT n = 0;
  if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all)) ||
      FAILED(all->GetCount(&n)))
    return false;
  for (UINT i = 0; i < n; i++) {
    Com<IMMDevice> d;
    Com<IPropertyStore> ps;
    PROPVARIANT v;
    PropVariantInit(&v);
    if (FAILED(all->Item(i, &d)) || FAILED(d->OpenPropertyStore(STGM_READ, &ps)) ||
        FAILED(ps->GetValue(PKEY_Device_FriendlyName, &v)))
      continue;
    bool hit = v.vt == VT_LPWSTR && wcsstr(v.pwszVal, part.c_str());
    PropVariantClear(&v);
    if (hit) {
      *out = d.p;
      d.p = nullptr;
      return true;
    }
  }
  return false;
}

class LoopbackAudio : public AudioSource {
 public:
  explicit LoopbackAudio(const Identity& w)
      : who(w.name), device(widen(config_value("audio.conf", w.id))) {}

  ~LoopbackAudio() override { stop(); }

  void start(int rate, int ch) override {
    stop();
    run = true;
    th = std::thread([this, rate, ch] { capture(rate, ch); });
  }

  void stop() override {
    run = false;
    if (th.joinable()) th.join();
    std::lock_guard<std::mutex> l(mu);
    q.clear();
  }

  size_t read(uint8_t* b, size_t n) override {
    std::lock_guard<std::mutex> l(mu);
    n = std::min(n, q.size());
    std::copy(q.begin(), q.begin() + n, b);
    q.erase(q.begin(), q.begin() + n);
    return n;
  }

 private:
  std::string who;
  std::wstring device;
  std::atomic<bool> run{false};
  std::thread th;
  std::mutex mu;
  std::deque<uint8_t> q;

  void capture(int rate, int ch) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
      Com<IMMDeviceEnumerator> en;
      Com<IMMDevice> dev;
      Com<IAudioClient> ac;
      Com<IAudioCaptureClient> cap;
      if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  IID_PPV_ARGS(&en))) ||
          !find_device(en.p, device, &dev)) {
        say("%s: audio output device not found", who.c_str());
        CoUninitialize();
        return;
      }
      WAVEFORMATEX f{};
      f.wFormatTag = WAVE_FORMAT_PCM;
      f.nChannels = (WORD)ch;
      f.nSamplesPerSec = rate;
      f.wBitsPerSample = 16;
      f.nBlockAlign = (WORD)(ch * 2);
      f.nAvgBytesPerSec = rate * f.nBlockAlign;
      // Windows converts rate, channels and format; 20 ms buffer
      DWORD fl = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                 AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
      if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&ac)) ||
          FAILED(ac->Initialize(AUDCLNT_SHAREMODE_SHARED, fl, 200000, 0, &f, nullptr)) ||
          FAILED(ac->GetService(IID_PPV_ARGS(&cap))) || FAILED(ac->Start())) {
        say("%s: cannot capture the output device", who.c_str());
        CoUninitialize();
        return;
      }
      say("%s: audio is taken from the %s output device", who.c_str(),
          device.empty() ? "default" : "configured");
      size_t limit = (size_t)f.nAvgBytesPerSec / 10;  // keep at most 100 ms, drop the rest
      while (run) {
        Sleep(4);
        UINT32 frames;
        BYTE* d;
        DWORD flags;
        while (SUCCEEDED(cap->GetBuffer(&d, &frames, &flags, nullptr, nullptr)) && frames) {
          size_t n = (size_t)frames * f.nBlockAlign;
          std::lock_guard<std::mutex> l(mu);
          if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
            q.insert(q.end(), n, 0);
          else
            q.insert(q.end(), d, d + n);
          if (q.size() > limit)
            q.erase(q.begin(), q.begin() + (q.size() - limit) / f.nBlockAlign * f.nBlockAlign);
          cap->ReleaseBuffer(frames);
        }
      }
      ac->Stop();
    }
    CoUninitialize();
  }
};
}  // namespace

std::unique_ptr<AudioSource> make_loopback_audio(const Identity& who) {
  return std::make_unique<LoopbackAudio>(who);
}
