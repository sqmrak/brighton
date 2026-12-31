#include "flutter_window.h"

#include <cmath>
#include <dwmapi.h>
#include <optional>
#include <shellapi.h>
#include <string>
#include <variant>

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#define DWMWCP_DEFAULT 0
#define DWMWCP_DONOTROUND 1
#endif

#include <flutter/standard_method_codec.h>

#include "flutter/generated_plugin_registrant.h"

FlutterWindow::FlutterWindow(const flutter::DartProject& project)
    : project_(project) {}

FlutterWindow::~FlutterWindow() {}

bool FlutterWindow::OnCreate() {
  if (!Win32Window::OnCreate()) {
    return false;
  }

  RECT frame = GetClientArea();

  // The size here must match the window dimensions to avoid unnecessary surface
  // creation / destruction in the startup path.
  flutter_controller_ = std::make_unique<flutter::FlutterViewController>(
      frame.right - frame.left, frame.bottom - frame.top, project_);
  // Ensure that basic setup of the controller was successful.
  if (!flutter_controller_->engine() || !flutter_controller_->view()) {
    return false;
  }
  RegisterPlugins(flutter_controller_->engine());
  SetChildContent(flutter_controller_->view()->GetNativeWindow());

  // the Flutter view covers the client area, so dropped files reach its window: it takes them in a subclass
  drop_channel_ = std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
      flutter_controller_->engine()->messenger(), "dev.brighton.app/drop",
      &flutter::StandardMethodCodec::GetInstance());
  window_channel_ = std::make_unique<flutter::MethodChannel<flutter::EncodableValue>>(
      flutter_controller_->engine()->messenger(), "dev.brighton.app/window",
      &flutter::StandardMethodCodec::GetInstance());
  window_channel_->SetMethodCallHandler([this](const auto& call, auto result) {
    if (call.method_name() == "compact") {
      CompactShape shape;
      if (const auto* value = std::get_if<double>(call.arguments())) {
        shape.aspect = *value;
      } else if (const auto* map = std::get_if<flutter::EncodableMap>(call.arguments())) {
        auto read_double = [map](const char* key, double fallback) -> double {
          auto it = map->find(flutter::EncodableValue(key));
          if (it == map->end()) return fallback;
          if (const auto* d = std::get_if<double>(&it->second)) return *d;
          if (const auto* i = std::get_if<int32_t>(&it->second)) return static_cast<double>(*i);
          if (const auto* l = std::get_if<int64_t>(&it->second)) return static_cast<double>(*l);
          return fallback;
        };
        auto read_bool = [map](const char* key, bool fallback) -> bool {
          auto it = map->find(flutter::EncodableValue(key));
          if (it == map->end()) return fallback;
          if (const auto* b = std::get_if<bool>(&it->second)) return *b;
          return fallback;
        };
        shape.aspect = read_double("aspect", shape.aspect);
        shape.width = read_double("width", 0);
        shape.height = read_double("height", 0);
        shape.body_width = read_double("bodyWidth", 0);
        shape.body_height = read_double("bodyHeight", 0);
        shape.corner = read_double("corner", 0);
        shape.sleep = read_double("sleep", 0);
        shape.tablet = read_bool("tablet", false);
        shape.older = read_bool("older", false);
        shape.landscape = read_bool("landscape", false);
        shape.valid = shape.width > 0 && shape.height > 0 && shape.body_width > 0 && shape.body_height > 0;
      }
      Compact(shape);
      result->Success();
    } else if (call.method_name() == "restore") {
      RestoreFromCompact();
      result->Success();
    } else if (call.method_name() == "move") {
      ReleaseCapture();
      SendMessageW(GetHandle(), WM_NCLBUTTONDOWN, HTCAPTION, 0);
      result->Success();
    } else {
      result->NotImplemented();
    }
  });

  HWND view = flutter_controller_->view()->GetNativeWindow();
  SetPropW(view, L"BrightonWindow", this);
  view_procedure_ = reinterpret_cast<WNDPROC>(
      SetWindowLongPtrW(view, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&FlutterWindow::ViewProcedure)));
  DragAcceptFiles(view, TRUE);
  DragAcceptFiles(GetHandle(), TRUE);

  flutter_controller_->engine()->SetNextFrameCallback([&]() {
    this->Show();
  });

  // Flutter can complete the first frame before the "show window" callback is
  // registered. The following call ensures a frame is pending to ensure the
  // window is shown. It is a no-op if the first frame hasn't completed yet.
  flutter_controller_->ForceRedraw();

  return true;
}

LRESULT CALLBACK FlutterWindow::ViewProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
  auto self = static_cast<FlutterWindow*>(GetPropW(window, L"BrightonWindow"));
  if (!self) return DefWindowProcW(window, message, wparam, lparam);
  if (message == WM_DROPFILES) {
    self->HandleDrop(reinterpret_cast<HDROP>(wparam));
    return 0;
  }
  return CallWindowProcW(self->view_procedure_, window, message, wparam, lparam);
}

void FlutterWindow::HandleDrop(HDROP drop) {
  flutter::EncodableList paths;
  UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
  for (UINT index = 0; index < count; index++) {
    UINT length = DragQueryFileW(drop, index, nullptr, 0);
    std::wstring path(length + 1, L'\0');
    DragQueryFileW(drop, index, path.data(), length + 1);
    path.resize(length);
    int bytes = WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (bytes <= 1) continue;
    std::string utf8(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, utf8.data(), bytes, nullptr, nullptr);
    utf8.resize(static_cast<size_t>(bytes - 1));
    paths.push_back(flutter::EncodableValue(utf8));
  }
  DragFinish(drop);
  if (drop_channel_ && !paths.empty()) {
    drop_channel_->InvokeMethod("drop", std::make_unique<flutter::EncodableValue>(paths));
  }
}

void FlutterWindow::Compact(const CompactShape& shape) {
  HWND window = GetHandle();
  if (!window || shape.aspect <= 0.1 || shape.aspect > 10) return;
  compact_shape_ = shape;
  if (!compact_) {
    placement_before_compact_.length = sizeof(placement_before_compact_);
    GetWindowPlacement(window, &placement_before_compact_);
    if (IsZoomed(window)) ShowWindow(window, SW_RESTORE);
    saved_style_ = GetWindowLongPtrW(window, GWL_STYLE);
    SetWindowLongPtrW(window, GWL_STYLE, (saved_style_ & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
    DWORD corner = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    compact_ = true;
  }
  MONITORINFO monitor{sizeof(monitor)};
  GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
  RECT work = monitor.rcWork;
  LONG height = static_cast<LONG>((work.bottom - work.top) * 0.85);
  LONG limit = static_cast<LONG>((work.right - work.left) * 0.85);
  if (height * shape.aspect > limit) height = static_cast<LONG>(limit / shape.aspect);
  LONG width = static_cast<LONG>(height * shape.aspect);
  LONG left = work.left + (work.right - work.left - width) / 2;
  LONG top = work.top + (work.bottom - work.top - height) / 2;
  SetWindowPos(window, nullptr, left, top, width, height,
               SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  ApplyCompactRegion();
}

void FlutterWindow::ApplyCompactRegion() {
  HWND window = GetHandle();
  if (!window || !compact_ || !compact_shape_.valid) return;
  RECT rect{};
  GetClientRect(window, &rect);
  const double win_w = static_cast<double>(rect.right - rect.left);
  const double win_h = static_cast<double>(rect.bottom - rect.top);
  if (win_w <= 0 || win_h <= 0) return;

  const auto& s = compact_shape_;
  const double logical_w = s.landscape ? s.height : s.width;
  const double logical_h = s.landscape ? s.width : s.height;
  const double scale_x = win_w / logical_w;
  const double scale_y = win_h / logical_h;

  // matches _DeviceBody.paint in app/flutter/lib/desktop_frame.dart (translate(4, 1.4))
  auto make_part = [&](double x, double y, double w, double h, double r) -> HRGN {
    double px = x + 4.0;
    double py = y + 1.4;
    double left, top, right, bottom;
    if (s.landscape) {
      // RotatedBox(quarterTurns: 1) rotates 90 deg clockwise
      left = (s.height - (py + h)) * scale_x;
      top = px * scale_y;
      right = (s.height - py) * scale_x;
      bottom = (px + w) * scale_y;
    } else {
      left = px * scale_x;
      top = py * scale_y;
      right = (px + w) * scale_x;
      bottom = (py + h) * scale_y;
    }
    int rx = static_cast<int>(std::lround(2.0 * r * scale_x));
    int ry = static_cast<int>(std::lround(2.0 * r * scale_y));
    return CreateRoundRectRgn(
        static_cast<int>(std::lround(left)),
        static_cast<int>(std::lround(top)),
        static_cast<int>(std::lround(right)),
        static_cast<int>(std::lround(bottom)),
        rx, ry);
  };

  HRGN region = make_part(0.0, 0.0, s.body_width, s.body_height, s.corner);
  if (!region) return;
  auto add_part = [&](double x, double y, double w, double h, double r) {
    HRGN part = make_part(x, y, w, h, r);
    if (part) {
      CombineRgn(region, region, part, RGN_OR);
      DeleteObject(part);
    }
  };
  add_part(s.sleep, -1.4, 10.0, 2.4, 0.6);
  if (!s.older) {
    for (bool lower : {false, true}) {
      if (s.tablet) {
        add_part(s.body_width - 1.0, lower ? 51.0 : 38.0, 2.3, 11.0, 1.0);
      } else {
        add_part(-1.3, lower ? 40.0 : 29.0, 2.8, 6.0, 1.0);
      }
    }
  }
  if (!SetWindowRgn(window, region, TRUE)) {
    DeleteObject(region);
  }
}

void FlutterWindow::RestoreFromCompact() {
  if (!compact_) return;
  compact_ = false;
  HWND window = GetHandle();
  SetWindowRgn(window, nullptr, TRUE);
  DWORD corner = DWMWCP_DEFAULT;
  DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
  SetWindowLongPtrW(window, GWL_STYLE, saved_style_);
  SetWindowPos(window, nullptr, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
  SetWindowPlacement(window, &placement_before_compact_);
}

void FlutterWindow::OnDestroy() {
  if (flutter_controller_) {
    HWND view = flutter_controller_->view()->GetNativeWindow();
    if (view_procedure_) SetWindowLongPtrW(view, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(view_procedure_));
    RemovePropW(view, L"BrightonWindow");
    drop_channel_ = nullptr;
    window_channel_ = nullptr;
    flutter_controller_ = nullptr;
  }

  Win32Window::OnDestroy();
}

LRESULT
FlutterWindow::MessageHandler(HWND hwnd, UINT const message,
                              WPARAM const wparam,
                              LPARAM const lparam) noexcept {
  // Give Flutter, including plugins, an opportunity to handle window messages.
  if (flutter_controller_) {
    std::optional<LRESULT> result =
        flutter_controller_->HandleTopLevelWindowProc(hwnd, message, wparam,
                                                      lparam);
    if (result) {
      return *result;
    }
  }

  switch (message) {
    case WM_DROPFILES:
      HandleDrop(reinterpret_cast<HDROP>(wparam));
      return 0;
    case WM_SIZE:
      if (compact_) {
        LRESULT res = Win32Window::MessageHandler(hwnd, message, wparam, lparam);
        ApplyCompactRegion();
        return res;
      }
      break;
    case WM_FONTCHANGE:
      flutter_controller_->engine()->ReloadSystemFonts();
      break;
  }

  return Win32Window::MessageHandler(hwnd, message, wparam, lparam);
}
