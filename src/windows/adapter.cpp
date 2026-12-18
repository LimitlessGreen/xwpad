// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
#include <winsock2.h>
#include <iphlpapi.h>
#include <windows.h>
#include <initguid.h>
#include <devpkey.h>
#include <cfgmgr32.h>
#include <setupapi.h>
#include <shellapi.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "adapter.h"

namespace {

struct Known {
  uint16_t vid, pid;
  const char* chip;
  const char* tested;
};

const Known KNOWN[] = {
#include "adapters.inc"  // generated from packaging/adapters.txt
};

// Device setup class "Universal Serial Bus devices", the class of winusb.inf.
const GUID USB_DEVICE_CLASS = {
    0x88bae032, 0x5a81, 0x49f0, {0xbc, 0x3d, 0xa4, 0xff, 0x13, 0x82, 0x16, 0xd6}};
// Through this interface libusb finds the adapter. Made up for xwpad.
const wchar_t INTERFACE_GUID[] = L"{6f0b7a52-3d0e-4c39-9d5f-2f7f4c1b8e13}";

struct Found {
  SP_DEVINFO_DATA dev;
  const Known* known;
  bool chosen, online;
  std::string name, instance;  // the instance ID also tells identical adapters apart
};

struct DeviceSet {
  HDEVINFO h;

  explicit DeviceSet(bool unplugged_too = false)
      : h(SetupDiGetClassDevsW(nullptr, L"USB", nullptr,
                               DIGCF_ALLCLASSES | (unplugged_too ? 0 : DIGCF_PRESENT))) {}

  ~DeviceSet() {
    if (h != INVALID_HANDLE_VALUE) SetupDiDestroyDeviceInfoList(h);
  }
};

std::string utf8(const wchar_t* w) {
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(n > 0 ? n - 1 : 0, '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  return s;
}

std::wstring property(HDEVINFO set, SP_DEVINFO_DATA& dev, DWORD which) {
  wchar_t b[1024] = {};
  if (!SetupDiGetDeviceRegistryPropertyW(set, &dev, which, nullptr, (BYTE*)b, sizeof b - 4,
                                         nullptr))
    return L"";
  return b;
}

std::string device_name(HDEVINFO set, SP_DEVINFO_DATA& dev) {
  wchar_t b[256] = {};
  DEVPROPTYPE type;
  // The name the adapter reports itself does not change with the driver.
  if (!SetupDiGetDevicePropertyW(set, &dev, &DEVPKEY_Device_BusReportedDeviceDesc, &type, (BYTE*)b,
                                 sizeof b - 2, nullptr, 0) ||
      !*b)
    return utf8(property(set, dev, SPDRP_DEVICEDESC).c_str());
  return utf8(b);
}

std::string instance_id(HDEVINFO set, SP_DEVINFO_DATA& dev) {
  wchar_t b[256] = {};
  SetupDiGetDeviceInstanceIdW(set, &dev, b, 255, nullptr);
  return utf8(b);
}

// Whether the network interface of the device is connected.
bool is_online(HDEVINFO set, SP_DEVINFO_DATA& dev) {
  HKEY key = SetupDiOpenDevRegKey(set, &dev, DICS_FLAG_GLOBAL, 0, DIREG_DRV, KEY_READ);
  if (key == INVALID_HANDLE_VALUE) return false;
  char id[64] = {};
  DWORD n = sizeof id - 1;
  const bool have = !RegQueryValueExA(key, "NetCfgInstanceId", nullptr, nullptr, (BYTE*)id, &n);
  RegCloseKey(key);
  if (!have) return false;
  ULONG size = 0;
  const ULONG flags = GAA_FLAG_SKIP_UNICAST | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                      GAA_FLAG_SKIP_DNS_SERVER;
  GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, nullptr, &size);
  std::vector<uint64_t> buffer(size / 8 + 512);
  size = buffer.size() * 8;
  auto* a = (IP_ADAPTER_ADDRESSES*)buffer.data();
  if (GetAdaptersAddresses(AF_UNSPEC, flags, nullptr, a, &size)) return false;
  for (; a; a = a->Next)
    if (!_stricmp(a->AdapterName, id)) return a->OperStatus == IfOperStatusUp;
  return false;
}

std::vector<Found> find(HDEVINFO set) {
  std::vector<Found> all;
  SP_DEVINFO_DATA dev{};
  dev.cbSize = sizeof dev;
  for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dev); i++) {
    unsigned vid, pid;
    if (swscanf(property(set, dev, SPDRP_HARDWAREID).c_str(), L"USB\\VID_%4x&PID_%4x", &vid,
                &pid) != 2)
      continue;
    const std::wstring service = property(set, dev, SPDRP_SERVICE);
    if (!_wcsicmp(service.c_str(), L"usbccgp")) continue;  // the Wi-Fi function is a child device
    for (const Known& k : KNOWN)
      if (k.vid == vid && k.pid == pid)
        all.push_back({dev, &k, !_wcsicmp(service.c_str(), L"WinUSB"), is_online(set, dev),
                       device_name(set, dev), instance_id(set, dev)});
  }
  return all;
}

int fail(const char* what) {
  const DWORD e = GetLastError();
  wchar_t text[256] = {};
  FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, text,
                 255, nullptr);
  fprintf(stderr, "%s: %s (0x%lx)\n", what, utf8(text).c_str(), e);
  return 1;
}

// Closes a running xwpad, which would keep the adapter open.
void stop_running() {
  HWND w = FindWindowW(L"xwpad", nullptr);
  if (!w) return;
  PostMessageW(w, WM_CLOSE, 0, 0);
  for (int i = 0; i < 50; i++) {
    HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\xwpad");
    if (!m) return;
    CloseHandle(m);
    Sleep(100);
  }
}

bool set_interface_guid(HDEVINFO set, SP_DEVINFO_DATA& dev) {
  HKEY key = SetupDiCreateDevRegKeyW(set, &dev, DICS_FLAG_GLOBAL, 0, DIREG_DEV, nullptr, nullptr);
  if (key == INVALID_HANDLE_VALUE) return false;
  wchar_t multi[64] = {};  // REG_MULTI_SZ ends with two zeros
  wcscpy(multi, INTERFACE_GUID);
  const LONG e = RegSetValueExW(key, L"DeviceInterfaceGUIDs", 0, REG_MULTI_SZ, (const BYTE*)multi,
                                (DWORD)((wcslen(multi) + 2) * sizeof(wchar_t)));
  RegCloseKey(key);
  SetLastError(e);
  return e == ERROR_SUCCESS;
}

// Without a driver, Windows chooses the best one.
bool install_driver(HDEVINFO set, SP_DEVINFO_DATA& dev, SP_DRVINFO_DATA_W* driver, bool& reboot) {
  // MinGW's import library for newdev.dll does not contain this function.
  using Install = BOOL(WINAPI*)(HWND, HDEVINFO, PSP_DEVINFO_DATA, SP_DRVINFO_DATA_W*, DWORD, PBOOL);
  HMODULE dll = LoadLibraryExW(L"newdev.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  auto install = dll ? (Install)(void*)GetProcAddress(dll, "DiInstallDevice") : nullptr;
  BOOL restart = FALSE;
  if (!install || !install(nullptr, set, &dev, driver, 0, &restart)) return false;
  reboot = restart;
  return true;
}

// Does what "Let me pick from a list of available drivers" does in Device Manager.
int use_winusb(HDEVINFO set, Found& f) {
  if (!set_interface_guid(set, f.dev)) return fail("Cannot prepare the adapter");
  // Drivers are only listed for the class of the device, so it has to leave the class "Net" first.
  const wchar_t class_guid[] = L"{88bae032-5a81-49f0-bc3d-a4ff138216d6}";
  if (!SetupDiSetDeviceRegistryPropertyW(set, &f.dev, SPDRP_CLASSGUID, (const BYTE*)class_guid,
                                         sizeof class_guid))
    return fail("Cannot change the device class");
  f.dev.ClassGuid = USB_DEVICE_CLASS;

  SP_DEVINSTALL_PARAMS_W params{};
  params.cbSize = sizeof params;
  if (!SetupDiGetDeviceInstallParamsW(set, &f.dev, &params)) return fail("Cannot read parameters");
  params.Flags |= DI_ENUMSINGLEINF;
  params.FlagsEx |= DI_FLAGSEX_ALLOWEXCLUDEDDRVS;
  GetWindowsDirectoryW(params.DriverPath, MAX_PATH - 20);
  wcscat(params.DriverPath, L"\\INF\\winusb.inf");
  if (!SetupDiSetDeviceInstallParamsW(set, &f.dev, &params)) return fail("Cannot set parameters");
  if (!SetupDiBuildDriverInfoList(set, &f.dev, SPDIT_CLASSDRIVER))
    return fail("Cannot list the WinUSB driver");
  SP_DRVINFO_DATA_W driver{};
  driver.cbSize = sizeof driver;
  if (!SetupDiEnumDriverInfoW(set, &f.dev, SPDIT_CLASSDRIVER, 0, &driver))
    return fail("Windows does not offer its WinUSB driver");
  if (!SetupDiSetSelectedDriverW(set, &f.dev, &driver)) return fail("Cannot select WinUSB");
  bool reboot = false;
  if (!install_driver(set, f.dev, &driver, reboot)) return fail("Cannot install WinUSB");
  if (reboot) fprintf(stderr, "Please restart Windows.\n");
  return 0;
}

// Lets Windows choose the best driver again, which is the one for Wi-Fi.
int restore(HDEVINFO set, Found& f) {
  HKEY key = SetupDiOpenDevRegKey(set, &f.dev, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_SET_VALUE);
  if (key != INVALID_HANDLE_VALUE) {
    RegDeleteValueW(key, L"DeviceInterfaceGUIDs");
    RegCloseKey(key);
  }
  bool reboot = false;
  if (!install_driver(set, f.dev, nullptr, reboot)) return fail("Cannot restore the Wi-Fi driver");
  if (reboot) fprintf(stderr, "Please restart Windows.\n");
  return 0;
}

// Forgets chosen adapters that are not plugged in, otherwise they would still have WinUSB when they
// come back. Windows then installs them like new ones.
int forget_unplugged() {
  DeviceSet set(true);
  if (set.h == INVALID_HANDLE_VALUE) return fail("Cannot list unplugged devices");
  for (Found& f : find(set.h)) {
    ULONG status, problem;
    if (!f.chosen || CM_Get_DevNode_Status(&status, &problem, f.dev.DevInst, 0) == CR_SUCCESS)
      continue;
    HKEY key = SetupDiOpenDevRegKey(set.h, &f.dev, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
    if (key == INVALID_HANDLE_VALUE) continue;
    wchar_t guid[64] = {};
    DWORD n = sizeof guid - 4;
    const bool ours =
        !RegQueryValueExW(key, L"DeviceInterfaceGUIDs", nullptr, nullptr, (BYTE*)guid, &n) &&
        !_wcsicmp(guid, INTERFACE_GUID);
    RegCloseKey(key);
    if (ours && !SetupDiCallClassInstaller(DIF_REMOVE, set.h, &f.dev))
      return fail("Cannot forget the unplugged adapter");
  }
  return 0;
}

bool elevated() {
  HANDLE token;
  TOKEN_ELEVATION e{};
  DWORD n = sizeof e;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
  const bool ok = GetTokenInformation(token, TokenElevation, &e, sizeof e, &n) && e.TokenIsElevated;
  CloseHandle(token);
  return ok;
}

// Runs the same command again with administrator rights. Its error text is passed through a file,
// because an elevated process does not inherit our output.
int run_elevated(const std::string& command) {
  wchar_t exe[MAX_PATH], dir[MAX_PATH], log[MAX_PATH];
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  GetTempPathW(MAX_PATH, dir);
  if (!GetTempFileNameW(dir, L"xwp", 0, log)) return fail("Cannot create a temporary file");
  const std::wstring args =
      L"adapter " + std::wstring(command.begin(), command.end()) + L" --log \"" + log + L"\"";
  SHELLEXECUTEINFOW s{};
  s.cbSize = sizeof s;
  s.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
  s.lpVerb = L"runas";
  s.lpFile = exe;
  s.lpParameters = args.c_str();
  s.nShow = SW_HIDE;
  DWORD code = 1;
  if (!ShellExecuteExW(&s)) {
    if (GetLastError() == ERROR_CANCELLED)
      fprintf(stderr, "Cancelled.\n");
    else
      fail("Cannot get administrator rights");
  } else {
    WaitForSingleObject(s.hProcess, INFINITE);
    GetExitCodeProcess(s.hProcess, &code);
    CloseHandle(s.hProcess);
    if (FILE* f = _wfopen(log, L"r")) {
      char line[512];
      while (fgets(line, sizeof line, f)) fputs(line, stderr);
      fclose(f);
    }
  }
  DeleteFileW(log);
  return (int)code;
}

}  // namespace

bool chosen_adapter(uint16_t& vid, uint16_t& pid) {
  DeviceSet set;
  for (const Found& f : find(set.h))
    if (f.chosen) {
      vid = f.known->vid;
      pid = f.known->pid;
      return true;
    }
  return false;
}

int adapter_main(int argc, char** argv) {
  const std::string cmd = argc > 1 ? argv[1] : "";
  const std::string id = cmd == "use" && argc > 2 ? argv[2] : "";
  if (argc > 3 && !strcmp(argv[argc - 2], "--log")) {
    wchar_t log[MAX_PATH] = {};  // argv is in the ANSI code page
    MultiByteToWideChar(CP_ACP, 0, argv[argc - 1], -1, log, MAX_PATH);
    _wfreopen(log, L"w", stderr);
  }
  DeviceSet set;
  if (set.h == INVALID_HANDLE_VALUE) return fail("Cannot list USB devices");
  std::vector<Found> all = find(set.h);

  if (cmd == "list") {
    for (const Found& f : all)
      printf("%04x:%04x\t%s\t%s\t%s\t%s\t%s\n", f.known->vid, f.known->pid, f.known->chip,
             f.known->tested,
             f.chosen   ? "chosen"
             : f.online ? "online"
                        : "free",
             f.name.c_str(), f.instance.c_str());
    return fflush(stdout);
  }
  if (cmd != "release" && id.empty()) {
    fprintf(stderr, "Usage: xwpad adapter list | use VID:PID | use INSTANCE-ID | release\n");
    return 2;
  }
  // Check everything before anything changes.
  const Found* wanted = nullptr;
  if (!id.empty()) {
    unsigned vid = 0, pid = 0;
    const bool by_instance = !_strnicmp(id.c_str(), "USB\\", 4);
    if (!by_instance && (id.size() != 9 || sscanf(id.c_str(), "%4x:%4x", &vid, &pid) != 2)) {
      fprintf(stderr, "Not a USB ID: %s\n", id.c_str());
      return 2;
    }
    for (const Found& f : all) {
      if (by_instance ? _stricmp(f.instance.c_str(), id.c_str()) != 0
                      : f.known->vid != vid || f.known->pid != pid)
        continue;
      if (wanted) {
        fprintf(stderr, "There are several adapters %s. Use the last column of \"list\" instead.\n",
                id.c_str());
        return 1;
      }
      wanted = &f;
    }
    if (!wanted) {
      fprintf(stderr, "The adapter %s is not plugged in or not supported.\n", id.c_str());
      return 1;
    }
  }
  if (!elevated()) return run_elevated(id.empty() ? cmd : cmd + " \"" + id + "\"");

  stop_running();
  for (Found& f : all)
    if (f.chosen && &f != wanted)  // only one adapter is used at a time
      if (int e = restore(set.h, f)) return e;
  if (int e = forget_unplugged()) return e;
  for (Found& f : all)
    if (&f == wanted && !f.chosen) return use_winusb(set.h, f);
  return 0;
}
