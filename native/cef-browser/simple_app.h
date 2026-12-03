#pragma once

#include <string>

#include "include/cef_app.h"
#include "include/cef_command_line.h"
#include "include/cef_client.h"

class SimpleApp final : public CefApp, public CefBrowserProcessHandler {
 public:
  explicit SimpleApp(std::wstring profile_root);

  CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override {
    return this;
  }

  void OnBeforeCommandLineProcessing(const CefString& process_type,
                                     CefRefPtr<CefCommandLine> command_line) override;
  void OnContextInitialized() override;
  CefRefPtr<CefClient> GetDefaultClient() override;

 private:
  const std::wstring profile_root_;
  CefRefPtr<CefClient> default_client_;

  IMPLEMENT_REFCOUNTING(SimpleApp);
};
