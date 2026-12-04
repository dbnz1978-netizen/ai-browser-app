// Copyright (c) 2026 OpenAI. All rights reserved.
// CEF is distributed under the BSD-style license from the upstream project.

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "include/cef_app.h"
#include "include/cef_sandbox_win.h"
#include "include/cef_version_info.h"
#include "tests/cefsimple/simple_app.h"

namespace {

std::filesystem::path GetExecutableDirectory() {
  std::vector<wchar_t> buffer(32768);
  const DWORD length = GetModuleFileNameW(
      nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || length >= buffer.size()) {
    throw std::runtime_error("Could not resolve the executable path.");
  }

  return std::filesystem::path(std::wstring(buffer.data(), length))
      .parent_path();
}

bool IsSmokeTest() {
  wchar_t smoke_flag[8] = {};
  const DWORD length = GetEnvironmentVariableW(
      L"AI_BROWSER_CEF_SMOKE_TEST", smoke_flag,
      static_cast<DWORD>(sizeof(smoke_flag) / sizeof(smoke_flag[0])));
  return length == 1 && smoke_flag[0] == L'1';
}

void AppendStartupTrace(const std::filesystem::path& app_data,
                        const std::string& message) {
  std::ofstream trace(app_data / L"cef-startup.trace",
                      std::ios::binary | std::ios::app);
  if (trace) {
    trace << message << '\n';
    trace.flush();
  }
}

void AppendBootstrapTrace(const std::string& message) {
  std::vector<wchar_t> buffer(32768);
  const DWORD length = GetTempPathW(
      static_cast<DWORD>(buffer.size()), buffer.data());
  if (length == 0 || length >= buffer.size()) {
    return;
  }
  std::ofstream trace(
      std::filesystem::path(std::wstring(buffer.data(), length)) /
          L"ai-browser-cef-bootstrap.trace",
      std::ios::binary | std::ios::app);
  if (trace) {
    trace << message << '\n';
    trace.flush();
  }
}

int RunMain(HINSTANCE instance, void* sandbox_info) {
  AppendBootstrapTrace("RunMain-entered");
  CefMainArgs main_args(instance);

  AppendBootstrapTrace("before-CefExecuteProcess");
  const int process_code = CefExecuteProcess(main_args, nullptr, sandbox_info);
  AppendBootstrapTrace("after-CefExecuteProcess: " + std::to_string(process_code));
  if (process_code >= 0) {
    return process_code;
  }

  std::filesystem::path executable_directory;
  std::filesystem::path profile_root;
  std::filesystem::path app_data;

  try {
    executable_directory = GetExecutableDirectory();
    profile_root = executable_directory / L"data" / L"session-data" /
                   L"cef-profiles" / L"root";
    // CI runs from a deeply nested CEF build directory. Use a short temporary
    // path for smoke tests to avoid Windows MAX_PATH issues in Chromium caches.
    if (IsSmokeTest()) {
      std::vector<wchar_t> profile_buffer(32768);
      const DWORD profile_length = GetEnvironmentVariableW(
          L"AI_BROWSER_CEF_PROFILE_ROOT", profile_buffer.data(),
          static_cast<DWORD>(profile_buffer.size()));
      if (profile_length > 0 && profile_length < profile_buffer.size()) {
        profile_root =
            std::filesystem::path(std::wstring(profile_buffer.data(), profile_length));
      }
    }
    app_data = executable_directory / L"data" / L"user-data" / L"cef-prototype";
    std::filesystem::create_directories(profile_root);
    std::filesystem::create_directories(app_data);
  } catch (const std::exception& error) {
    const std::string message =
        std::string("Не удалось подготовить переносимые данные CEF: ") +
        error.what();
    if (!IsSmokeTest()) {
      MessageBoxA(nullptr, message.c_str(), "AI Browser", MB_OK | MB_ICONERROR);
    }
    return 1;
  }

  AppendStartupTrace(app_data, "entrypoint-main-process");

  CefSettings settings;
#if defined(CEF_USE_BOOTSTRAP)
  // Production bootstrap builds must receive sandbox information from the
  // matching official CEF bootstrap executable. Never continue without it.
  if (!sandbox_info) {
    AppendStartupTrace(app_data, "sandbox-info-missing");
    if (!IsSmokeTest()) {
      MessageBoxW(nullptr,
                  L"Не удалось инициализировать защитную среду Chromium. "
                  L"Браузер не будет запущен без песочницы.",
                  L"AI Browser",
                  MB_OK | MB_ICONERROR);
    }
    return 2;
  }
  AppendStartupTrace(app_data, "sandbox-info-received-from-bootstrap");
#else
  // The standard public CEF binary distribution does not include the matching
  // M138+ Windows bootstrap. This explicit no-sandbox mode is for CI
  // integration testing only and must not be used for user releases.
  settings.no_sandbox = true;
  AppendStartupTrace(app_data, "sandbox-disabled-development-build");
#endif
  CefString(&settings.root_cache_path) = profile_root.wstring();
  settings.persist_session_cookies = true;
  CefString(&settings.locale) = L"ru";
  CefString(&settings.accept_language_list) = L"ru-RU,ru,en-US,en";
  CefString(&settings.log_file) = (app_data / L"cef.log").wstring();
  settings.log_severity = LOGSEVERITY_INFO;

  CefRefPtr<SimpleApp> app(new SimpleApp(profile_root.wstring()));
  AppendStartupTrace(app_data, "before-cef-initialize");
  if (!CefInitialize(main_args, settings, app.get(), sandbox_info)) {
    AppendStartupTrace(app_data, "cef-initialize-failed");
    if (!IsSmokeTest()) {
      MessageBoxW(nullptr,
                  L"Не удалось запустить Chromium Embedded Framework. "
                  L"Подробности находятся в data\\user-data\\cef-prototype\\cef.log.",
                  L"AI Browser",
                  MB_OK | MB_ICONERROR);
    }
    return 3;
  }

  AppendStartupTrace(app_data, "cef-initialize-succeeded");
  CefRunMessageLoop();
  AppendStartupTrace(app_data, "cef-message-loop-finished");
  CefShutdown();
  AppendStartupTrace(app_data, "cef-shutdown-completed");
  return 0;
}

}  // namespace

#if defined(CEF_USE_BOOTSTRAP)

CEF_BOOTSTRAP_EXPORT int RunWinMain(HINSTANCE instance,
                                    LPWSTR command_line,
                                    int show_command,
                                    void* sandbox_info,
                                    cef_version_info_t* /*version_info*/) {
  UNREFERENCED_PARAMETER(command_line);
  UNREFERENCED_PARAMETER(show_command);
  return RunMain(instance, sandbox_info);
}

#else

int APIENTRY wWinMain(HINSTANCE instance,
                      HINSTANCE previous_instance,
                      LPWSTR command_line,
                      int show_command) {
  UNREFERENCED_PARAMETER(previous_instance);
  UNREFERENCED_PARAMETER(command_line);
  UNREFERENCED_PARAMETER(show_command);

  void* sandbox_info = nullptr;
#if defined(CEF_USE_SANDBOX)
  CefScopedSandboxInfo scoped_sandbox;
  sandbox_info = scoped_sandbox.sandbox_info();
#endif

  return RunMain(instance, sandbox_info);
}

#endif
