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

#if defined(CEF_USE_BOOTSTRAP)
#include "include/base/cef_logging.h"
#include "include/wrapper/cef_certificate_util_win.h"
#include "include/wrapper/cef_library_loader.h"
#include "include/wrapper/cef_util_win.h"
#endif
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
  const DWORD configured_length = GetEnvironmentVariableW(
      L"AI_BROWSER_CEF_BOOTSTRAP_TRACE", buffer.data(),
      static_cast<DWORD>(buffer.size()));

  std::filesystem::path trace_path;
  if (configured_length > 0 && configured_length < buffer.size()) {
    // CI can provide a low-integrity shared trace path so sandboxed renderer
    // processes can append diagnostics without weakening their token.
    trace_path = std::filesystem::path(
        std::wstring(buffer.data(), configured_length));
  } else {
    const DWORD temp_length = GetTempPathW(
        static_cast<DWORD>(buffer.size()), buffer.data());
    if (temp_length == 0 || temp_length >= buffer.size()) {
      return;
    }
    // Sandboxed renderer processes may not inherit the custom trace
    // environment variable. Use the same low-integrity CI directory as the
    // configured path so the fallback remains writable by restricted tokens.
    trace_path = std::filesystem::path(
        std::wstring(buffer.data(), temp_length)) /
        L"ai-browser-cef-bootstrap-logs" / L"loader.trace";
  }

  std::ofstream trace(trace_path, std::ios::binary | std::ios::app);
  if (trace) {
    trace << message << '\n';
    trace.flush();
  }
}


#if defined(CEF_USE_BOOTSTRAP)

constexpr char kRequiredThumbprint[] = "";
constexpr bool kAllowUnsigned = false;
constexpr bool kRequireMatchingThumbprints = false;

#if CEF_API_ADDED(15101)
constexpr char kCefCertificateThumbprint[] =
    "3906F72B1D5FA45A6334A8590495FAEB93347E5B";
#endif

static_assert(sizeof(kRequiredThumbprint) == 1 ||
                  sizeof(kRequiredThumbprint) ==
                      cef_certificate_util::kThumbprintLength + 1,
              "Invalid required Authenticode thumbprint.");

HMODULE GetClientModuleHandle() {
  HMODULE module = nullptr;
  const BOOL success = GetModuleHandleExW(
      GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
          GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
      reinterpret_cast<LPCWSTR>(&GetClientModuleHandle), &module);
  if (!success || !module) {
    throw std::runtime_error(
        "Could not resolve the AI Browser client DLL module.");
  }
  return module;
}

const char* RequiredThumbprint(std::string* executable_thumbprint) {
  if constexpr (sizeof(kRequiredThumbprint) ==
                cef_certificate_util::kThumbprintLength + 1) {
    return kRequiredThumbprint;
  }
  if (!kAllowUnsigned && kRequireMatchingThumbprints &&
      executable_thumbprint &&
      executable_thumbprint->length() ==
          cef_certificate_util::kThumbprintLength) {
    return executable_thumbprint->c_str();
  }
  return nullptr;
}

bool VerifyCodeSigningAndLoad(CefScopedLibraryLoader& library_loader,
                              cef_version_info_t* version_info) {
  cef::logging::ScopedEarlySupport scoped_logging({});
  AppendBootstrapTrace("cef-library-loader-started");

  if (!version_info) {
    AppendBootstrapTrace("cef-version-info-missing");
    return false;
  }

  const std::wstring command_line = GetCommandLineW();
  const int command_line_length = static_cast<int>(command_line.size());
  const int utf8_length = command_line_length > 0
      ? WideCharToMultiByte(CP_UTF8, 0, command_line.data(),
                            command_line_length, nullptr, 0, nullptr, nullptr)
      : 0;
  std::string command_line_utf8;
  if (utf8_length > 0) {
    command_line_utf8.assign(static_cast<size_t>(utf8_length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, command_line.data(),
                        command_line_length, command_line_utf8.data(),
                        utf8_length, nullptr, nullptr);
    AppendBootstrapTrace("cef-process-command-line-before-loader:" +
                         command_line_utf8);
  } else {
    AppendBootstrapTrace("cef-process-command-line-before-loader-unavailable");
  }

  const bool is_renderer =
      command_line.find(L"--type=renderer") != std::wstring::npos;
  if (is_renderer) {
    AppendBootstrapTrace("cef-process-renderer-before-loader");
  }

  if (library_loader.LoadInSubProcessAssert(version_info)) {
    AppendBootstrapTrace("cef-library-loaded-subprocess");

    // A renderer-specific marker is written only after the strict CEF loader
    // accepts this process and verifies the libcef version/signature path.
    if (is_renderer) {
      AppendBootstrapTrace("cef-library-loaded-renderer");
    } else if (command_line.find(L"renderer") != std::wstring::npos) {
      AppendBootstrapTrace("cef-subprocess-command-line-mentions-renderer");
    } else {
      AppendBootstrapTrace("cef-subprocess-command-line-not-renderer");
    }
    return true;
  }

  AppendBootstrapTrace("cef-library-loader-not-subprocess");

  std::string executable_thumbprint;
  const std::wstring& executable_path = cef_util::GetExePath();
  cef_certificate_util::ThumbprintsInfo executable_info;
  cef_certificate_util::ValidateCodeSigningAssert(
      executable_path, RequiredThumbprint(nullptr), kAllowUnsigned,
      &executable_info);
  if (executable_info.IsSignedAndValid()) {
    executable_thumbprint = executable_info.valid_thumbprints[0];
    if (executable_thumbprint.length() !=
        cef_certificate_util::kThumbprintLength) {
      throw std::runtime_error(
          "Unexpected executable certificate thumbprint length.");
    }
  }

  const std::wstring client_dll_path =
      cef_util::GetModulePath(GetClientModuleHandle());
  cef_certificate_util::ValidateCodeSigningAssert(
      client_dll_path, RequiredThumbprint(&executable_thumbprint),
      kAllowUnsigned);

  std::wstring libcef_dll_path;
  const char* libcef_thumbprint =
      RequiredThumbprint(&executable_thumbprint);
  bool libcef_allow_unsigned = kAllowUnsigned;

#if CEF_API_ADDED(15101)
  if (version_info->size >= CEF_VERSION_INFO_SIZE_WITH_INSTALLER_ERROR &&
      version_info->libcef_path) {
    libcef_dll_path = version_info->libcef_path;
    if (!version_info->libcef_is_bundled) {
      libcef_thumbprint = kCefCertificateThumbprint;
      libcef_allow_unsigned = false;
    }
  } else
#endif
  {
    const size_t separator = executable_path.find_last_of(L"/\\");
    if (separator == std::wstring::npos) {
      throw std::runtime_error(
          "Could not resolve the executable directory for libcef.dll.");
    }
    libcef_dll_path =
        executable_path.substr(0, separator + 1) + L"libcef.dll";
  }

  const bool loaded = library_loader.LoadInMainAssert(
      libcef_dll_path.c_str(), libcef_thumbprint, libcef_allow_unsigned,
      version_info);
  if (loaded) {
    AppendBootstrapTrace("cef-code-signatures-validated");
    AppendBootstrapTrace("cef-library-loaded-main");
  }
  return loaded;
}

#endif  // defined(CEF_USE_BOOTSTRAP)


int RunMain(HINSTANCE instance,
            void* sandbox_info,
            cef_version_info_t* version_info) {
  AppendBootstrapTrace("RunMain-entered");
  CefMainArgs main_args(instance);
#if defined(CEF_USE_BOOTSTRAP)
  if (!sandbox_info) {
    AppendBootstrapTrace("sandbox-info-missing");
    return 2;
  }
  AppendBootstrapTrace("sandbox-info-received-from-bootstrap");

  CefScopedLibraryLoader library_loader;
  try {
    if (!VerifyCodeSigningAndLoad(library_loader, version_info)) {
      AppendBootstrapTrace("cef-library-load-failed");
      return 4;
    }
  } catch (const std::exception& error) {
    AppendBootstrapTrace(std::string("cef-library-loader-error: ") + error.what());
    return 4;
  }
#else
  UNREFERENCED_PARAMETER(version_info);
#endif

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
  AppendStartupTrace(app_data, "sandbox-info-received-from-bootstrap");
  AppendStartupTrace(app_data, "cef-library-loaded-main");
  AppendStartupTrace(app_data, "cef-code-signatures-validated");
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
                                    cef_version_info_t* version_info) {
  UNREFERENCED_PARAMETER(command_line);
  UNREFERENCED_PARAMETER(show_command);
  return RunMain(instance, sandbox_info, version_info);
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

  return RunMain(instance, sandbox_info, nullptr);
}

#endif
