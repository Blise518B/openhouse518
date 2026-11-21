// 518: see tray.hpp.
#include "tray.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <string>
#include <vector>

namespace openhouse::overlay {
namespace {
constexpr UINT kTrayMessage = WM_APP + 1;
constexpr UINT kOpenCommand = 1, kQuitCommand = 2;
constexpr wchar_t kClassName[] = L"openhouse518.tray";
constexpr wchar_t kWindowClass[] = L"GLFW30";  // GLFW's window class: the desktop window's
constexpr wchar_t kWindowTitle[] = L"openhouse";

std::wstring Wide(const std::string& utf8) {
  if (utf8.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
  std::wstring out(size_t(std::max(n, 0)), L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), out.data(), n);
  return out;
}

// The picture averaged down to side x side (the tray shows 16 to 32 pixels of it).
HICON MakeIcon(const uint8_t* rgba, int size, int side) {
  std::vector<uint32_t> pixels(size_t(side) * side);
  for (int y = 0; y < side; ++y)
    for (int x = 0; x < side; ++x) {
      const int x0 = x * size / side, x1 = std::max(x0 + 1, (x + 1) * size / side);
      const int y0 = y * size / side, y1 = std::max(y0 + 1, (y + 1) * size / side);
      uint64_t r = 0, g = 0, b = 0, a = 0;
      for (int v = y0; v < y1; ++v)
        for (int u = x0; u < x1; ++u) {
          const uint8_t* p = rgba + (size_t(v) * size + u) * 4;
          r += uint64_t(p[0]) * p[3]; g += uint64_t(p[1]) * p[3]; b += uint64_t(p[2]) * p[3]; a += p[3];
        }
      const uint64_t n = uint64_t(x1 - x0) * (y1 - y0);
      const uint32_t alpha = uint32_t(a / n);
      const uint32_t red = a ? uint32_t(r / a) : 0, green = a ? uint32_t(g / a) : 0, blue = a ? uint32_t(b / a) : 0;
      pixels[size_t(y) * side + x] = (alpha << 24) | (red << 16) | (green << 8) | blue;  // BGRA in memory
    }
  BITMAPV5HEADER header{};
  header.bV5Size = sizeof header;
  header.bV5Width = side;
  header.bV5Height = -side;  // top-down
  header.bV5Planes = 1;
  header.bV5BitCount = 32;
  header.bV5Compression = BI_BITFIELDS;
  header.bV5RedMask = 0x00FF0000; header.bV5GreenMask = 0x0000FF00; header.bV5BlueMask = 0x000000FF; header.bV5AlphaMask = 0xFF000000;
  void* bits = nullptr;
  const HDC screen = GetDC(nullptr);
  const HBITMAP color = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS, &bits, nullptr, 0);
  ReleaseDC(nullptr, screen);
  if (!color || !bits) return nullptr;
  std::copy(pixels.begin(), pixels.end(), static_cast<uint32_t*>(bits));
  const HBITMAP mask = CreateBitmap(side, side, 1, 1, nullptr);
  ICONINFO info{};
  info.fIcon = TRUE;
  info.hbmMask = mask;
  info.hbmColor = color;
  const HICON icon = CreateIconIndirect(&info);
  DeleteObject(color);
  DeleteObject(mask);
  return icon;
}
}  // namespace

struct Tray::Impl {
  HWND window = nullptr;
  HICON icon = nullptr;
  NOTIFYICONDATAW data{};
  UINT taskbarCreated = 0;
  bool shown = false;
  Action action = Action::None;

  static LRESULT CALLBACK Proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self && message == kTrayMessage) {
      if (lparam == WM_LBUTTONUP || lparam == WM_LBUTTONDBLCLK) {
        self->action = Action::OpenWindow;
      } else if (lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU) {
        const HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, kOpenCommand, L"Open window");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kQuitCommand, L"Quit");
        SetMenuDefaultItem(menu, kOpenCommand, FALSE);
        POINT at{};
        GetCursorPos(&at);
        SetForegroundWindow(window);  // or the menu stays open when clicking elsewhere
        const UINT chosen = UINT(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, at.x, at.y, 0, window, nullptr));
        DestroyMenu(menu);
        PostMessageW(window, WM_NULL, 0, 0);
        if (chosen == kOpenCommand) self->action = Action::OpenWindow;
        else if (chosen == kQuitCommand) self->action = Action::Quit;
      }
      return 0;
    }
    // Explorer restarted: its new taskbar has none of the old icons.
    if (self && self->taskbarCreated && message == self->taskbarCreated) {
      self->shown = Shell_NotifyIconW(NIM_ADD, &self->data) != FALSE;
      return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
  }
};

bool Tray::Create(const uint8_t* rgba, int size, const std::string& tip) {
  if (impl_) return true;
  auto* impl = new Impl;
  const HINSTANCE instance = GetModuleHandleW(nullptr);
  WNDCLASSEXW cls{};
  cls.cbSize = sizeof cls;
  cls.lpfnWndProc = Impl::Proc;
  cls.hInstance = instance;
  cls.lpszClassName = kClassName;
  RegisterClassExW(&cls);
  // A top-level window that is never shown: a message-only one doesn't get "TaskbarCreated".
  impl->window = CreateWindowExW(0, kClassName, L"openhouse tray", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
  if (!impl->window) { delete impl; return false; }
  SetWindowLongPtrW(impl->window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(impl));
  impl->taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
  impl->icon = MakeIcon(rgba, size, 32);
  impl->data.cbSize = sizeof impl->data;
  impl->data.hWnd = impl->window;
  impl->data.uID = 1;
  impl->data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  impl->data.uCallbackMessage = kTrayMessage;
  impl->data.hIcon = impl->icon;
  lstrcpynW(impl->data.szTip, Wide(tip).c_str(), int(std::size(impl->data.szTip)));
  // No taskbar yet (started before Explorer was): "TaskbarCreated" adds it.
  impl->shown = Shell_NotifyIconW(NIM_ADD, &impl->data) != FALSE;
  impl_ = impl;
  return true;
}

bool Tray::Shown() const { return impl_ && impl_->shown; }

void Tray::SetTip(const std::string& tip) {
  if (!impl_) return;
  const std::wstring wide = Wide(tip);
  if (wide == impl_->data.szTip) return;
  lstrcpynW(impl_->data.szTip, wide.c_str(), int(std::size(impl_->data.szTip)));
  Shell_NotifyIconW(NIM_MODIFY, &impl_->data);
}

Tray::Action Tray::Poll() {
  if (!impl_) return Action::None;
  MSG message;
  while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }
  const Action action = impl_->action;
  impl_->action = Action::None;
  return action;
}

void Tray::Destroy() {
  if (!impl_) return;
  Shell_NotifyIconW(NIM_DELETE, &impl_->data);
  if (impl_->icon) DestroyIcon(impl_->icon);
  if (impl_->window) DestroyWindow(impl_->window);
  delete impl_;
  impl_ = nullptr;
}

namespace {
struct Search { DWORD process = 0; HWND found = nullptr; };

BOOL CALLBACK FindDesktopWindow(HWND window, LPARAM param) {
  auto* search = reinterpret_cast<Search*>(param);
  wchar_t cls[64] = L"", title[64] = L"";
  GetClassNameW(window, cls, int(std::size(cls)));
  if (lstrcmpW(cls, kWindowClass) != 0 || !IsWindowVisible(window)) return TRUE;
  GetWindowTextW(window, title, int(std::size(title)));
  if (lstrcmpW(title, kWindowTitle) != 0) return TRUE;
  DWORD process = 0;
  GetWindowThreadProcessId(window, &process);
  if (search->process && process != search->process) return TRUE;
  search->found = window;
  return FALSE;
}
}  // namespace

unsigned long OpenDesktopWindow() {
  Search search;
  EnumWindows(FindDesktopWindow, reinterpret_cast<LPARAM>(&search));
  if (search.found) {
    if (IsIconic(search.found)) ShowWindow(search.found, SW_RESTORE);
    SetForegroundWindow(search.found);
    return 0;
  }
  wchar_t self[MAX_PATH] = L"";
  if (!GetModuleFileNameW(nullptr, self, MAX_PATH)) return 0;
  std::wstring command = L"\"" + std::wstring(self) + L"\" --desktop";
  STARTUPINFOW startup{};
  startup.cb = sizeof startup;
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(self, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) return 0;
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return process.dwProcessId;
}

void CloseDesktopWindow(unsigned long processId) {
  if (!processId) return;
  Search search;
  search.process = processId;
  EnumWindows(FindDesktopWindow, reinterpret_cast<LPARAM>(&search));
  if (search.found) PostMessageW(search.found, WM_CLOSE, 0, 0);
}

}  // namespace openhouse::overlay

#else  // not Windows: no tray

namespace openhouse::overlay {
struct Tray::Impl {};
bool Tray::Create(const uint8_t*, int, const std::string&) { return false; }
bool Tray::Shown() const { return false; }
void Tray::SetTip(const std::string&) {}
Tray::Action Tray::Poll() { return Action::None; }
void Tray::Destroy() {}
unsigned long OpenDesktopWindow() { return 0; }
void CloseDesktopWindow(unsigned long) {}
}  // namespace openhouse::overlay

#endif
