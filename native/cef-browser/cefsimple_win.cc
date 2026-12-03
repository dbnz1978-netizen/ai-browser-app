// Copyright (c) 2026 OpenAI. All rights reserved.
// CEF is distributed under the BSD-style license from the upstream project.

#include <windows.h>

#include <filesystem>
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

int RunMain(HINSTANCE instance, void* sandbox_info) {
  CefMainArgs main_args(instance);

  const int process_code = CefExecuteProcess(main_args, nullptr, sandbox_info);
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
    app_data = executable_directory / L"data" / L"user-data" / L"cef-prototype";
    std::filesystem::create_directories(profile_root);
    std::filesystem::create_directories(app_data);
  } catch (const std::exception& error) {
    const std::string message =
        std::string("Не удалось подготовить переносимые данные CEF: ") +
        error.what();
    MessageBoxA(nullptr, message.c_str(), "AI Browser", MB_OK | MB_ICONERROR);
    return 1;
  }

  CefSettings settings;
  if (!sandbox_info) {
    settings.no_sandbox = true;
  }

  // All browser profiles must be children of this portable root directory.
  CefString(&settings.root_cache_path) = profile_root.wstring();
  settings.persist_session_cookies = true;
  CefString(&settings.locale) = L"ru";
  CefString(&settings.accept_language_list) = L"ru-RU,ru,en-US,en";
  CefString(&settings.log_file) = (app_data / L"cef.log").wstring();
  settings.log_severity = LOGSEVERITY_WARNING;

  CefRefPtr<SimpleApp> app(new SimpleApp(profile_root.wstring()));
  if (!CefInitialize(main_args, settings, app.get(), sandbox_info)) {
    MessageBoxW(nullptr,
                L"Не удалось запустить Chromium Embedded Framework. "
                L"Подробности находятся в data\\user-data\\cef-prototype\\cef.log.",
                L"AI Browser",
                MB_OK | MB_ICONERROR);
    return CefGetExitCode();
  }

  CefRunMessageLoop();
  CefShutdown();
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
