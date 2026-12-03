#pragma once

#include <memory>

#include "include/cef_app.h"
#include "include/cef_client.h"

class SimpleApp final : public CefApp, public CefBrowserProcessHandler {
 public:
  SimpleApp();

  CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override {
    return this;
  }

  void OnContextInitialized() override;
  CefRefPtr<CefClient> GetDefaultClient() override;

 private:
  CefRefPtr<CefClient> default_client_;

  IMPLEMENT_REFCOUNTING(SimpleApp);
};
