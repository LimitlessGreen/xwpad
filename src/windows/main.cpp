// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// xwpad for Windows: Xbox controllers on a Realtek Wi-Fi adapter (devourer, WinUSB driver) as
// XInput gamepads (ViGEmBus). Usage: xwpad [-c channel] [-p] [-v] [-l logfile] Controlled through
// the notification area icon (right click). Output goes to the console xwpad was started from,
// otherwise to %ProgramData%\xwpad\xwpad.log.
// Files in %ProgramData%\xwpad: names.conf ("a1b2 Black"), audio.conf (see audio.cpp), <id>.battery
// (level kind name)
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <unistd.h>
#include <windows.h>
#include <shellapi.h>
#include "../core/diag.h"
#include "adapter.h"
#include "platform_win.h"
static std::atomic<bool> stop{false};
static HWND win = nullptr;

enum { WM_TRAY = WM_APP + 1, WM_NOTE, WM_QUIT_REQ };

enum {
  ID_PAIR = 1,
  ID_UNPAIR,
  ID_ALL_OFF,
  ID_MOTORS,
  ID_TONE,
  ID_AUTOSTART,
  ID_QUIT,
  ID_OPEN,
  ID_UPDATE,
  ID_OFF = 100
};  // ID_OFF + slot

static const char* RUN_KEY = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::string data_dir() {
  const char* p = getenv("ProgramData");
  std::string d = std::string(p ? p : "C:\\ProgramData") + "\\xwpad";
  CreateDirectoryA(d.c_str(), nullptr);
  return d;
}

std::string config_value(const std::string& file, const std::string& id) {
  std::ifstream f(data_dir() + "\\" + file);
  std::string z, k, rest, any;
  while (std::getline(f, z)) {
    if (!z.empty() && z.back() == '\r') z.pop_back();
    std::istringstream s(z);
    if (s >> k && std::getline(s >> std::ws, rest)) {
      if (k == id) return rest;
      if (k == "*") any = rest;
    }
  }
  return any;
}

static std::wstring widen(const std::string& s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring w(n ? n - 1 : 0, L'\0');
  if (n) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
  return w;
}

static void note(const std::string& title,
                 const std::string& text) {  // Windows notification, callable from any thread
  if (win)
    PostMessageW(win, WM_NOTE, 0,
                 (LPARAM) new std::pair<std::wstring, std::wstring>(widen(title), widen(text)));
}

static const char* LEVEL[] = {"~10%", "~40%", "~70%", "100%"};

struct WindowsPlatform : Platform {
  std::mutex mu;
  std::map<std::string, std::string> bat;  // ID -> battery text for the menu

  std::unique_ptr<Gamepad> gamepad(const Identity& w) override { return make_vigem_gamepad(w); }

  std::unique_ptr<AudioSource> audio(const Identity& w) override { return make_loopback_audio(w); }

  void battery(const Identity& w, const Battery* b) override {
    std::string p = data_dir() + "\\" + w.id + ".battery", t = p + ".tmp";
    {
      std::lock_guard<std::mutex> l(mu);
      if (b)
        bat[w.id] = std::string(b->rechargeable ? "Rechargeable battery " : "Battery ") +
                    LEVEL[b->level & 3];
      else
        bat.erase(w.id);
    }
    if (!b) {
      DeleteFileA(p.c_str());
      return;
    }
    if (FILE* o = fopen(t.c_str(), "w")) {
      fprintf(o, "%d %s %s\n", b->level, b->rechargeable ? "rechargeable" : "disposable",
              w.name.c_str());
      fclose(o);
      MoveFileExA(t.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    if (b->level == 0)
      note("Controller " + w.name,
           std::string(b->rechargeable ? "Rechargeable battery " : "Battery ") + LEVEL[b->level]);
  }

  void link(const Identity& w, int slot, bool up) override {
    note("Controller " + w.name + (up ? " connected" : " disconnected"),
         up ? "Slot " + std::to_string(slot) : "");
  }

  std::string name_for(const Identity& w) override { return config_value("names.conf", w.id); }

  std::string battery_text(const std::string& id) {
    std::lock_guard<std::mutex> l(mu);
    auto i = bat.find(id);
    return i == bat.end() ? "" : i->second;
  }
};

static WindowsPlatform platform;
static Radio radio;
static Hub hub(radio, platform);
static std::atomic<bool> motors{false}, pair{false}, unpair{false};
static std::atomic<int> off_slot{-1};  // 0 = all

static std::atomic<bool> update_available{false};

static bool start_program(const wchar_t* name);

static bool autostart() {
  char b[MAX_PATH];
  DWORD n = sizeof b;
  return RegGetValueA(HKEY_CURRENT_USER, RUN_KEY, "xwpad", RRF_RT_REG_SZ, nullptr, b, &n) ==
         ERROR_SUCCESS;
}

static void set_autostart(bool on) {
  HKEY k;
  if (RegOpenKeyExA(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k)) return;
  if (on) {
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string v = std::string("\"") + exe + "\"";
    RegSetValueExA(k, "xwpad", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)v.size() + 1);
  } else
    RegDeleteValueA(k, "xwpad");
  RegCloseKey(k);
}

// An installed xwpad starts at sign-in from its first start on, so that controllers simply work.
// The menu can switch this off for good.
static void autostart_once() {
  wchar_t exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  const std::wstring self = exe;
  const std::wstring uninstaller = self.substr(0, self.find_last_of(L'\\') + 1) + L"uninstall.exe";
  if (GetFileAttributesW(uninstaller.c_str()) == INVALID_FILE_ATTRIBUTES) return;
  HKEY k;
  DWORD disposition = 0;
  if (RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\xwpad", 0, nullptr, 0, KEY_WRITE, nullptr, &k,
                      &disposition))
    return;
  RegCloseKey(k);
  if (disposition == REG_CREATED_NEW_KEY) set_autostart(true);
}

static void tray(DWORD op, const wchar_t* tip = nullptr, const std::wstring* title = nullptr,
                 const std::wstring* text = nullptr) {
  NOTIFYICONDATAW n{};
  n.cbSize = sizeof n;
  n.hWnd = win;
  n.uID = 1;
  n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  n.uCallbackMessage = WM_TRAY;
  n.hIcon = (HICON)LoadImageW(GetModuleHandleW(nullptr), L"APP", IMAGE_ICON, 0, 0,
                              LR_DEFAULTSIZE | LR_SHARED);
  if (!n.hIcon) n.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512)) /* IDI_APPLICATION */;
  wcsncpy(n.szTip, tip ? tip : L"xwpad", 127);
  if (title) {
    n.uFlags |= NIF_INFO;
    wcsncpy(n.szInfoTitle, title->c_str(), 63);
    wcsncpy(n.szInfo, text->c_str(), 255);
    n.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
    n.hBalloonIcon = n.hIcon;
  }
  Shell_NotifyIconW(op, &n);
}

static void menu() {
  HMENU m = CreatePopupMenu();
  AppendMenuW(m, MF_STRING, ID_OPEN, L"Open xwpad…");
  if (update_available) AppendMenuW(m, MF_STRING, ID_UPDATE, L"Install update…");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  int n = 0;
  for (auto& c : hub.all)
    if (c->used && c->linked) {
      n++;
      std::string b = platform.battery_text(c->ident.id),
                  t = std::to_string(c->no) + ": " + c->ident.name + (b.empty() ? "" : " – " + b);
      HMENU s = CreatePopupMenu();
      AppendMenuW(s, MF_STRING, ID_OFF + c->no, L"Switch off");
      AppendMenuW(m, MF_POPUP, (UINT_PTR)s, widen(t).c_str());
    }
  if (!n) AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"No controller connected");
  UINT none = n ? 0 : MF_GRAYED;
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  if (radio.pairing())
    AppendMenuW(m, MF_STRING, ID_UNPAIR, L"Stop pairing");
  else
    AppendMenuW(m, MF_STRING, ID_PAIR, L"Pair a controller…");
  AppendMenuW(m, MF_STRING | none, ID_ALL_OFF, L"Switch all off");
  AppendMenuW(m, MF_STRING | none, ID_MOTORS, L"Motor test");
  AppendMenuW(m, MF_STRING | none, ID_TONE, L"Test tone");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING | (autostart() ? MF_CHECKED : 0), ID_AUTOSTART, L"Start at sign-in");
  AppendMenuW(m, MF_STRING, ID_QUIT, L"Quit");
  POINT p;
  GetCursorPos(&p);
  SetForegroundWindow(win);  // otherwise the menu does not close on a click elsewhere
  TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, win, nullptr);
  PostMessageW(win, WM_NULL, 0, 0);
  DestroyMenu(m);
}

static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  static UINT taskbar = RegisterWindowMessageW(L"TaskbarCreated");
  if (msg == taskbar) {
    tray(NIM_ADD);
    return 0;
  }  // Explorer was restarted
  switch (msg) {
    case WM_TRAY:
      if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU)
        menu();
      return 0;
    case WM_NOTE: {
      auto* x = (std::pair<std::wstring, std::wstring>*)lp;
      tray(NIM_MODIFY, nullptr, &x->first, &x->second);
      delete x;
      return 0;
    }
    case WM_COMMAND: {
      int id = LOWORD(wp);
      if (id == ID_PAIR) {
        pair = true;
        note("Ready to pair for 2 minutes", "Hold the pair button on the controller for 3 seconds");
      } else if (id == ID_UNPAIR)
        unpair = true;
      else if (id == ID_ALL_OFF)
        off_slot = 0;
      else if (id == ID_MOTORS)
        motors = true;
      else if (id == ID_TONE)
        Headset::tone_requests++;
      else if (id == ID_AUTOSTART)
        set_autostart(!autostart());
      else if (id == ID_OPEN || id == ID_UPDATE)
        start_program(L"xwpad-app.exe");
      else if (id == ID_QUIT) {
        stop = true;
        DestroyWindow(h);
      } else if (id > ID_OFF && id <= ID_OFF + Hub::MAX)
        off_slot = id - ID_OFF;
      return 0;
    }
    case WM_QUIT_REQ: DestroyWindow(h); return 0;
    case WM_DESTROY:
      tray(NIM_DELETE);
      PostQuitMessage(0);
      return 0;
    case WM_ENDSESSION:
      if (wp) {
        off_slot = 0;
        Sleep(300);
        stop = true;
      }
      return 0;  // sign-out or shutdown: switch the controllers off
    case WM_POWERBROADCAST:
      if (wp == PBT_APMSUSPEND) {
        off_slot = 0;
        Sleep(300);
      }
      return TRUE;  // before standby
  }
  return DefWindowProcW(h, msg, wp, lp);
}

static BOOL WINAPI on_ctrl(DWORD) {
  stop = true;
  if (win) PostMessageW(win, WM_QUIT_REQ, 0, 0);
  return TRUE;
}

static void console_or_log() {  // GUI program: print to the calling console, otherwise to a file
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    freopen("CONOUT$", "w", stderr);
    freopen("CONOUT$", "w", stdout);
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(on_ctrl, TRUE);
  } else
    freopen((data_dir() + "\\xwpad.log").c_str(), "w", stderr);
  setvbuf(stderr, nullptr, _IONBF, 0);
}

static uint16_t env_hex(const char* k, uint16_t def) {
  const char* e = getenv(k);
  return e ? (uint16_t)strtoul(e, nullptr, 16) : def;
}

static std::wstring beside_us(const wchar_t* name) {
  wchar_t exe[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  const std::wstring self = exe;
  return self.substr(0, self.find_last_of(L'\\') + 1) + name;
}

// Runs xwpad-update.exe, which respects the setting of the user. Exit code 10: there is a newer
// version.
static bool look_for_update() {
  const std::wstring path = beside_us(L"xwpad-update.exe");
  std::wstring command = L"\"" + path + L"\" auto";
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                      nullptr, nullptr, &si, &pi))
    return false;
  DWORD code = 0;
  WaitForSingleObject(pi.hProcess, INFINITE);
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return code == 10;
}

// Starts another program from our directory.
static bool start_program(const wchar_t* name) {
  const std::wstring path = beside_us(name);
  return (INT_PTR)ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL) >
         32;
}

int main(int c, char** v) {
  if (c > 1 && std::string(v[1]) == "adapter") {
    // A GUI program has no output in a terminal of its own accord. Redirected output is kept.
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if ((!out || out == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS)) {
      freopen("CONOUT$", "w", stdout);
      freopen("CONOUT$", "w", stderr);
    }
    const int result = adapter_main(c - 1, v + 1);
    fflush(nullptr);
    return result;
  }
  // Before opening the log, which belongs to the instance that is already running.
  HANDLE once = CreateMutexW(nullptr, TRUE, L"Local\\xwpad");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    return 1;
  }
  console_or_log();
  if (!getenv("DEVOURER_LOG_LEVEL")) _putenv("DEVOURER_LOG_LEVEL=warn");
  uint8_t chan = 0;
  bool p = false;
  int o;  // chan 0 = automatic
  while ((o = getopt(c, v, "c:pvl:")) != -1) {
    if (o == 'c')
      chan = (uint8_t)atoi(optarg);
    else if (o == 'p')
      p = true;
    else if (o == 'v')
      g_verbose = true;
    else if (o == 'l') {
      if (!(g_log = fopen(optarg, "w"))) {
        perror(optarg);
        return 2;
      }
    } else
      return 2;
  }
  timeBeginPeriod(1);  // otherwise Sleep/sleep_for have a 15.6 ms granularity, but gamepads are
                       // polled every 4 ms
  radio.on_frame = [](const uint8_t* d, size_t n) { hub.on_frame(d, n); };
  radio.on_report = [](Tx& t, bool lost, unsigned r) { t.to->report(t, lost, r); };
  uint16_t vid = 0, pid = 0;
  if (!getenv("XWPAD_VID") && !chosen_adapter(vid, pid)) {
    say("no adapter chosen");
    if (!start_program(L"xwpad-app.exe"))
      MessageBoxW(nullptr, L"Choose a Wi-Fi adapter first: xwpad adapter use VID:PID", L"xwpad",
                  MB_ICONINFORMATION);
    _exit(1);
  }
  if (!radio.open(env_hex("XWPAD_VID", vid), env_hex("XWPAD_PID", pid), chan, p)) {
    MessageBoxW(nullptr,
                L"The Wi-Fi adapter could not be started. Unplug it, plug it in again and start "
                L"xwpad once more.",
                L"xwpad", MB_ICONERROR);
    _exit(1);
  }
  static Diag diag(radio, hub);  // for xwpad-dev, same commands as the menu
  diag.on_command = [](const std::string& z) {
    std::istringstream s(z);
    std::string cmd, arg;
    s >> cmd >> arg;
    if (cmd == "pair")
      (arg == "off" ? unpair : pair) = true;
    else if (cmd == "motor-test")
      motors = true;
    else if (cmd == "test-tone")
      Headset::tone_requests++;
    else if (cmd == "off") {
      if (arg.empty())
        off_slot = 0;
      else
        for (auto& x : hub.all)
          if (x->used && x->ident.id == arg) off_slot = x->no;
    }
  };
  diag.start();
  WNDCLASSW wc{};
  wc.lpfnWndProc = proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"xwpad";
  RegisterClassW(&wc);
  win = CreateWindowW(L"xwpad", L"xwpad", 0, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance,
                      nullptr);  // invisible, only receives messages
  tray(NIM_ADD);
  autostart_once();
  say("ready, use the notification area icon");
  std::thread pads([] {
    while (!stop) {
      if (motors.exchange(false)) hub.motor_test(stop);
      if (int s = off_slot.exchange(-1); s >= 0) {
        if (!s)
          hub.power_off("");
        else if (auto& x = hub.all[s - 1]; x->used)
          hub.power_off(x->ident.id);
      }
      hub.tick();
      std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
  });
  std::thread([] {  // ends with the process
    std::this_thread::sleep_for(
        std::chrono::minutes(1));  // the network may not be ready at sign-in
    for (bool told = false;; std::this_thread::sleep_for(std::chrono::hours(6))) {
      update_available = look_for_update();
      if (update_available && !told) {
        told = true;
        note("A new version of xwpad is available", "Open xwpad to install the update");
      }
    }
  })
      .detach();
  std::thread air([] {
    while (!stop) {
      radio.pump();
      if (pair.exchange(false)) hub.pair();
      if (unpair.exchange(false)) hub.pair(false);
      hub.housekeeping();
    }
  });
  MSG m;
  while (GetMessageW(&m, nullptr, 0, 0) > 0) {
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }
  stop = true;
  pads.join();
  air.join();
  diag.stop();
  radio.close();
  for (auto& x : hub.all)
    if (x->used) x->shutdown();
  if (g_verbose) print_counts();
  ReleaseMutex(once);
  fflush(nullptr);
  _exit(0);
}
