// Copyright (c) 2026 OpenAI. All rights reserved.
// CEF is distributed under the BSD-style license from the upstream project.

#include "tests/cefsimple/simple_app.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <windows.h>

#include "include/cef_browser.h"
#include "include/cef_callback.h"
#include "include/cef_cookie.h"
#include "include/cef_request_context.h"
#include "include/cef_request_context_handler.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_fill_layout.h"
#include "include/views/cef_button.h"
#include "include/views/cef_label_button.h"
#include "include/views/cef_panel.h"
#include "include/views/cef_textfield.h"
#include "include/views/cef_window.h"
#include "include/internal/cef_types_wrappers.h"
#include "include/wrapper/cef_helpers.h"

namespace {

constexpr int kTabsBarId = 100;
constexpr int kNavigationBarId = 101;
constexpr int kContentPanelId = 102;
constexpr int kAddressFieldId = 103;

constexpr int kBackButtonId = 10;
constexpr int kForwardButtonId = 11;
constexpr int kReloadButtonId = 12;
constexpr int kGoButtonId = 13;
constexpr int kAddProfileButtonId = 14;
constexpr int kProfileButtonIdBase = 1000;

void WriteSmokeTrace(const std::filesystem::path& profile_root,
                     const std::string& message) {
  wchar_t smoke_flag[8] = {};
  const DWORD length = GetEnvironmentVariableW(
      L"AI_BROWSER_CEF_SMOKE_TEST", smoke_flag,
      static_cast<DWORD>(sizeof(smoke_flag) / sizeof(smoke_flag[0])));
  if (length != 1 || smoke_flag[0] != L'1') {
    return;
  }

  std::ofstream trace(profile_root / L"cef-smoke.trace",
                      std::ios::binary | std::ios::app);
  if (trace) {
    trace << message << '\n';
    trace.flush();
  }
}

class PopupWindowDelegate final : public CefWindowDelegate {
 public:
  explicit PopupWindowDelegate(CefRefPtr<CefBrowserView> browser_view)
      : browser_view_(browser_view) {}

  void OnWindowCreated(CefRefPtr<CefWindow> window) override {
    window_ = window;
    window_->SetToFillLayout();
    window_->AddChildView(browser_view_);
    window_->Show();
  }

  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override {
    browser_view_ = nullptr;
    window_ = nullptr;
  }

  bool CanClose(CefRefPtr<CefWindow> window) override {
    const auto browser = browser_view_ ? browser_view_->GetBrowser() : nullptr;
    return !browser || browser->GetHost()->TryCloseBrowser();
  }

  CefSize GetPreferredSize(CefRefPtr<CefView> view) override {
    return CefSize(920, 680);
  }

  cef_runtime_style_t GetWindowRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

 private:
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefBrowserView> browser_view_;

  IMPLEMENT_REFCOUNTING(PopupWindowDelegate);
};

class BrowserWindow;

class ProfileRequestContextHandler final : public CefRequestContextHandler {
 public:
  ProfileRequestContextHandler(BrowserWindow* owner, int profile_id)
      : owner_(owner), profile_id_(profile_id) {}

  void OnRequestContextInitialized(
      CefRefPtr<CefRequestContext> request_context) override;

 private:
  // BrowserWindow is retained by SimpleApp::default_client_ for the lifetime
  // of CEF. The handler is owned by that window's profile entry.
  BrowserWindow* const owner_;
  const int profile_id_;

  IMPLEMENT_REFCOUNTING(ProfileRequestContextHandler);
};

class ProfileCookieManagerReadyCallback final : public CefCompletionCallback {
 public:
  ProfileCookieManagerReadyCallback(BrowserWindow* owner, int profile_id)
      : owner_(owner), profile_id_(profile_id) {}
  void OnComplete() override;

 private:
  BrowserWindow* const owner_;
  const int profile_id_;
  IMPLEMENT_REFCOUNTING(ProfileCookieManagerReadyCallback);
};

class ProfileCookieSetCallback final : public CefSetCookieCallback {
 public:
  ProfileCookieSetCallback(BrowserWindow* owner, int profile_id)
      : owner_(owner), profile_id_(profile_id) {}
  void OnComplete(bool success) override;

 private:
  BrowserWindow* const owner_;
  const int profile_id_;
  IMPLEMENT_REFCOUNTING(ProfileCookieSetCallback);
};

class ProfileCookieFlushCallback final : public CefCompletionCallback {
 public:
  ProfileCookieFlushCallback(BrowserWindow* owner, int profile_id)
      : owner_(owner), profile_id_(profile_id) {}
  void OnComplete() override;

 private:
  BrowserWindow* const owner_;
  const int profile_id_;
  IMPLEMENT_REFCOUNTING(ProfileCookieFlushCallback);
};

class ProfileCookieVisitor final : public CefCookieVisitor {
 public:
  ProfileCookieVisitor(BrowserWindow* owner,
                       int profile_id,
                       std::string expected_name,
                       std::string expected_value)
      : owner_(owner),
        profile_id_(profile_id),
        expected_name_(std::move(expected_name)),
        expected_value_(std::move(expected_value)) {}

  bool Visit(const CefCookie& cookie,
             int count,
             int total,
             bool& delete_cookie) override;

 private:
  BrowserWindow* const owner_;
  const int profile_id_;
  const std::string expected_name_;
  const std::string expected_value_;
  bool found_ = false;
  IMPLEMENT_REFCOUNTING(ProfileCookieVisitor);
};

class BrowserWindow final : public CefWindowDelegate,
                            public CefButtonDelegate,
                            public CefTextfieldDelegate,
                            public CefBrowserViewDelegate,
                            public CefClient,
                            public CefDisplayHandler,
                            public CefLifeSpanHandler,
                            public CefLoadHandler {
 public:
  explicit BrowserWindow(std::wstring profile_root)
      : profile_root_(std::move(profile_root)) {}

  void Create() {
    CEF_REQUIRE_UI_THREAD();
    WriteSmokeTrace(profile_root_, "browser-window-create-entered");

    root_panel_ = CefPanel::CreatePanel(this);
    tabs_bar_ = CefPanel::CreatePanel(this);
    navigation_bar_ = CefPanel::CreatePanel(this);
    content_panel_ = CefPanel::CreatePanel(this);

    root_panel_->SetID(kRootPanelId);
    tabs_bar_->SetID(kTabsBarId);
    navigation_bar_->SetID(kNavigationBarId);
    content_panel_->SetID(kContentPanelId);

    CefBoxLayoutSettings root_settings;
    root_settings.horizontal = false;
    root_settings.between_child_spacing = 0;
    root_settings.default_flex = 0;
    const auto root_layout = root_panel_->SetToBoxLayout(root_settings);

    CefBoxLayoutSettings row_settings;
    row_settings.horizontal = true;
    row_settings.between_child_spacing = 7;
    row_settings.default_flex = 0;
    tabs_bar_->SetToBoxLayout(row_settings);
    navigation_bar_->SetToBoxLayout(row_settings);
    content_panel_->SetToFillLayout();

    root_panel_->AddChildView(tabs_bar_);
    root_panel_->AddChildView(navigation_bar_);
    root_panel_->AddChildView(content_panel_);
    root_layout->SetFlexForView(content_panel_, 1);

    back_button_ = CreateButton(L"Назад", kBackButtonId);
    forward_button_ = CreateButton(L"Вперёд", kForwardButtonId);
    reload_button_ = CreateButton(L"Обновить", kReloadButtonId);
    address_field_ = CefTextfield::CreateTextfield(this);
    address_field_->SetID(kAddressFieldId);
    address_field_->SetPlaceholderText(L"Введите адрес сайта");
    go_button_ = CreateButton(L"Перейти", kGoButtonId);

    navigation_bar_->AddChildView(back_button_);
    navigation_bar_->AddChildView(forward_button_);
    navigation_bar_->AddChildView(reload_button_);
    navigation_bar_->AddChildView(address_field_);
    navigation_bar_->AddChildView(go_button_);

    const auto navigation_layout = navigation_bar_->GetLayout()->AsBoxLayout();
    if (navigation_layout) {
      navigation_layout->SetFlexForView(address_field_, 1);
    }

    // Request contexts initialize asynchronously. Their BrowserViews are
    // created later from OnRequestContextInitialized callbacks.
    active_tab_index_ = -1;
    CreateProfileTab(1, L"Аккаунт 1");
    CreateProfileTab(2, L"Аккаунт 2");

    for (auto& tab : tabs_) {
      tabs_bar_->AddChildView(tab.tab_button);
    }
    new_profile_button_ = CreateButton(L"+ Аккаунт", kAddProfileButtonId);
    new_profile_button_->SetMinimumSize(CefSize(116, 34));
    tabs_bar_->AddChildView(new_profile_button_);
    UpdateNavigationButtons();
    WriteSmokeTrace(profile_root_, "before-create-top-level-window");

    window_ = CefWindow::CreateTopLevelWindow(this);
    WriteSmokeTrace(profile_root_,
                    window_ ? "create-top-level-window-returned-window"
                            : "create-top-level-window-returned-null");
  }

  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override {
    return this;
  }

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override {
    return this;
  }

  CefRefPtr<CefLoadHandler> GetLoadHandler() override {
    return this;
  }

  void OnWindowCreated(CefRefPtr<CefWindow> window) override {
    CEF_REQUIRE_UI_THREAD();
    WriteSmokeTrace(profile_root_, "window-created-callback");
    window_ = window;
    window_->SetTitle(L"AI Browser — тест CEF");
    window_->SetToFillLayout();
    window_->AddChildView(root_panel_);
    window_->Show();
    root_panel_->Layout();
    content_panel_->Layout();
    UpdateNavigationButtons();
  }

  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override {
    CEF_REQUIRE_UI_THREAD();
    window_ = nullptr;
    root_panel_ = nullptr;
    tabs_bar_ = nullptr;
    navigation_bar_ = nullptr;
    content_panel_ = nullptr;
    new_profile_button_ = nullptr;
    tabs_.clear();
    CefQuitMessageLoop();
  }

  bool CanClose(CefRefPtr<CefWindow> window) override {
    CEF_REQUIRE_UI_THREAD();
    for (const auto& tab : tabs_) {
      const auto browser = tab.browser_view ? tab.browser_view->GetBrowser() : nullptr;
      if (browser && !browser->GetHost()->TryCloseBrowser()) {
        return false;
      }
    }
    return true;
  }

  CefRect GetInitialBounds(CefRefPtr<CefWindow> window) override {
    return CefRect(80, 60, 1280, 860);
  }

  CefSize GetPreferredSize(CefRefPtr<CefView> view) override {
    switch (view->GetID()) {
      case kTabsBarId:
        return CefSize(1200, 46);
      case kNavigationBarId:
        return CefSize(1200, 48);
      case kAddressFieldId:
        return CefSize(560, 34);
      case kContentPanelId:
        return CefSize(1200, 720);
      default:
        return CefSize(104, 34);
    }
  }

  cef_runtime_style_t GetWindowRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

  bool OnPopupBrowserViewCreated(
      CefRefPtr<CefBrowserView> browser_view,
      CefRefPtr<CefBrowserView> popup_browser_view,
      bool is_devtools) override {
    CEF_REQUIRE_UI_THREAD();
    CefWindow::CreateTopLevelWindow(
        new PopupWindowDelegate(popup_browser_view));
    return true;
  }

  void OnButtonPressed(CefRefPtr<CefButton> button) override {
    CEF_REQUIRE_UI_THREAD();
    if (!button) {
      return;
    }

    const int button_id = button->GetID();
    if (button_id == kAddProfileButtonId) {
      AddProfileTab();
      return;
    }

    switch (button_id) {
      case kBackButtonId:
        NavigateHistory(-1);
        return;
      case kForwardButtonId:
        NavigateHistory(1);
        return;
      case kReloadButtonId:
        ReloadActiveTab();
        return;
      case kGoButtonId:
        NavigateAddress();
        return;
      default:
        break;
    }

    for (size_t i = 0; i < tabs_.size(); ++i) {
      if (tabs_[i].tab_button &&
          tabs_[i].tab_button->GetID() == button_id) {
        ActivateTab(static_cast<int>(i));
        return;
      }
    }
  }

  bool OnKeyEvent(CefRefPtr<CefTextfield> textfield,
                  const CefKeyEvent& event) override {
    if (textfield && textfield->GetID() == kAddressFieldId &&
        event.type == KEYEVENT_RAWKEYDOWN && event.windows_key_code == 0x0D) {
      NavigateAddress();
      return true;
    }
    return false;
  }

  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
    CEF_REQUIRE_UI_THREAD();
    if (browser) {
      ++created_browser_count_;
      WriteSmokeTrace(profile_root_, "browser-created-" +
                      std::to_string(created_browser_count_));
      WriteSmokeReadyMarker();
    }
  }

  void OnAddressChange(CefRefPtr<CefBrowser> browser,
                       CefRefPtr<CefFrame> frame,
                       const CefString& url) override {
    CEF_REQUIRE_UI_THREAD();
    if (!frame || !frame->IsMain()) {
      return;
    }
    const int index = FindTab(browser);
    if (index == active_tab_index_ && address_field_) {
      address_field_->SetText(url);
    }
  }

  void OnTitleChange(CefRefPtr<CefBrowser> browser,
                     const CefString& title) override {
    CEF_REQUIRE_UI_THREAD();
    const int index = FindTab(browser);
    if (index < 0 || index >= static_cast<int>(tabs_.size())) {
      return;
    }

    const std::wstring page_title = title.ToWString();
    CefString label = tabs_[index].name + L" — " + page_title.substr(0, 36);
    tabs_[index].tab_button->SetText(label);
  }

  void OnLoadingStateChange(CefRefPtr<CefBrowser> browser,
                            bool is_loading,
                            bool can_go_back,
                            bool can_go_forward) override {
    CEF_REQUIRE_UI_THREAD();
    if (FindTab(browser) == active_tab_index_) {
      if (back_button_) {
        back_button_->SetEnabled(can_go_back);
      }
      if (forward_button_) {
        forward_button_->SetEnabled(can_go_forward);
      }
      if (reload_button_) {
        reload_button_->SetEnabled(!is_loading);
      }
    }
  }

  void OnProfileCookieManagerReady(int profile_id) {
    CEF_REQUIRE_UI_THREAD();
    Tab* tab = FindTabById(profile_id);
    if (!tab || !tab->cookie_manager) {
      WriteSmokeTrace(profile_root_,
                      "profile-cookie-manager-unavailable-" +
                          std::to_string(profile_id));
      cookie_test_failed_ = true;
      return;
    }
    tab->cookie_manager_ready = true;
    WriteSmokeTrace(profile_root_,
                    "profile-cookie-manager-ready-" +
                        std::to_string(profile_id));
    StartCookiePersistenceTestIfReady();
  }

  void OnProfileCookieSet(int profile_id, bool success) {
    CEF_REQUIRE_UI_THREAD();
    Tab* tab = FindTabById(profile_id);
    if (!tab) {
      return;
    }
    tab->cookie_set_completed = true;
    tab->cookie_operation_succeeded = success;
    if (!success) {
      cookie_test_failed_ = true;
      WriteSmokeTrace(profile_root_,
                      "profile-cookie-set-failed-" +
                          std::to_string(profile_id));
      return;
    }
    WriteSmokeTrace(profile_root_,
                    "profile-cookie-set-" + std::to_string(profile_id));
    if (AllProfilesCookieSet()) {
      FlushProfileCookieStores();
    }
  }

  void OnProfileCookieFlushed(int profile_id) {
    CEF_REQUIRE_UI_THREAD();
    Tab* tab = FindTabById(profile_id);
    if (!tab) {
      return;
    }
    tab->cookie_flush_completed = true;
    WriteSmokeTrace(profile_root_,
                    "profile-cookie-flushed-" + std::to_string(profile_id));
    if (tabs_[0].cookie_flush_completed && tabs_[1].cookie_flush_completed) {
      cookie_flow_complete_ = true;
      WriteSmokeTrace(profile_root_, "cookie-write-flushed");
      CreateBrowserViewsWhenContextsReady();
    }
  }

  void OnProfileCookieVisited(int profile_id, bool found_expected_cookie) {
    CEF_REQUIRE_UI_THREAD();
    Tab* tab = FindTabById(profile_id);
    if (!tab) {
      return;
    }
    tab->cookie_visit_completed = true;
    tab->cookie_operation_succeeded = found_expected_cookie;
    WriteSmokeTrace(profile_root_,
                    found_expected_cookie
                        ? "profile-cookie-verified-" + std::to_string(profile_id)
                        : "profile-cookie-value-mismatch-" +
                              std::to_string(profile_id));
    if (tabs_[0].cookie_visit_completed && tabs_[1].cookie_visit_completed) {
      cookie_test_failed_ =
          !tabs_[0].cookie_operation_succeeded ||
          !tabs_[1].cookie_operation_succeeded;
      cookie_flow_complete_ = !cookie_test_failed_;
      WriteSmokeTrace(profile_root_,
                      cookie_flow_complete_ ? "cookie-persistence-verified"
                                            : "cookie-persistence-verification-failed");
      CreateBrowserViewsWhenContextsReady();
    }
  }

  void OnProfileRequestContextInitialized(
      int profile_id,
      CefRefPtr<CefRequestContext> request_context) {
    CEF_REQUIRE_UI_THREAD();

    auto it = tabs_.begin();
    while (it != tabs_.end() && it->id != profile_id) {
      ++it;
    }
    if (it == tabs_.end()) {
      return;
    }

    if (!request_context) {
      WriteSmokeTrace(profile_root_,
                      "profile-request-context-callback-null-" +
                          std::to_string(profile_id));
      return;
    }
    // Be robust if CEF delivers the initialization callback before the
    // CreateContext call has assigned its returned reference to the tab.
    if (!it->request_context) {
      it->request_context = request_context;
    }
    if (!it->request_context->IsSame(request_context)) {
      WriteSmokeTrace(profile_root_,
                      "profile-request-context-callback-mismatch-" +
                          std::to_string(profile_id));
      return;
    }

    it->request_context_ready = true;
    WriteSmokeTrace(profile_root_,
                    "profile-context-initialized-" +
                        std::to_string(profile_id));
    CreateBrowserViewsWhenContextsReady();
  }

 private:
  struct Tab {
    int id = 0;
    std::wstring name;
    bool activate_when_ready = false;
    bool request_context_ready = false;
    bool cookie_manager_ready = false;
    bool cookie_set_completed = false;
    bool cookie_flush_completed = false;
    bool cookie_visit_completed = false;
    bool cookie_operation_succeeded = false;
    CefRefPtr<CefRequestContext> request_context;
    CefRefPtr<ProfileRequestContextHandler> request_context_handler;
    CefRefPtr<CefCookieManager> cookie_manager;
    CefRefPtr<CefBrowserView> browser_view;
    CefRefPtr<CefLabelButton> tab_button;
  };

  static constexpr int kRootPanelId = 99;

  CefRefPtr<CefLabelButton> CreateButton(const CefString& text, int id) {
    auto button = CefLabelButton::CreateLabelButton(this, text);
    button->SetID(id);
    button->SetMinimumSize(CefSize(84, 34));
    return button;
  }

  Tab* FindTabById(int profile_id) {
    for (auto& tab : tabs_) {
      if (tab.id == profile_id) {
        return &tab;
      }
    }
    return nullptr;
  }

  static std::string GetCookieTestMode() {
    char mode[16] = {};
    const DWORD length = GetEnvironmentVariableA(
        "AI_BROWSER_CEF_COOKIE_TEST_MODE", mode,
        static_cast<DWORD>(sizeof(mode)));
    if (length == 0 || length >= sizeof(mode)) {
      return {};
    }
    return std::string(mode, length);
  }

  static std::string ExpectedCookieValue(int profile_id) {
    return profile_id == 1 ? "ai-browser-account-1" : "ai-browser-account-2";
  }

  bool IsSmokeTestEnabled() const {
    wchar_t smoke_flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_SMOKE_TEST", smoke_flag,
        static_cast<DWORD>(sizeof(smoke_flag) / sizeof(smoke_flag[0])));
    return length == 1 && smoke_flag[0] == L'1';
  }

  bool AllProfilesCookieSet() const {
    return tabs_.size() == 2 &&
           tabs_[0].cookie_set_completed && tabs_[1].cookie_set_completed &&
           tabs_[0].cookie_operation_succeeded &&
           tabs_[1].cookie_operation_succeeded;
  }

  void StartCookiePersistenceTestIfReady() {
    CEF_REQUIRE_UI_THREAD();
    if (cookie_test_started_ || tabs_.size() != 2 ||
        !tabs_[0].cookie_manager_ready || !tabs_[1].cookie_manager_ready) {
      return;
    }
    cookie_test_started_ = true;

    const std::string mode = GetCookieTestMode();
    if (mode == "write") {
      const char cookie_name[] = "ai_browser_session_probe";
      const CefString cookie_url = L"https://example.com/";
      for (auto& tab : tabs_) {
        CefCookie cookie;
        const std::string expected_value = ExpectedCookieValue(tab.id);
        CefString(&cookie.name).FromASCII(cookie_name);
        CefString(&cookie.value).FromASCII(expected_value.c_str());
        CefString(&cookie.path).FromASCII("/");
        cookie.has_expires = false;  // persist_session_cookies stores this cookie.
        const bool accepted = tab.cookie_manager->SetCookie(
            cookie_url, cookie, new ProfileCookieSetCallback(this, tab.id));
        if (!accepted) {
          cookie_test_failed_ = true;
          WriteSmokeTrace(profile_root_,
                          "profile-cookie-set-request-rejected-" +
                              std::to_string(tab.id));
        }
      }
      return;
    }

    if (mode == "verify") {
      const std::string cookie_name = "ai_browser_session_probe";
      const CefString cookie_url = L"https://example.com/";
      for (auto& tab : tabs_) {
        const bool accepted = tab.cookie_manager->VisitUrlCookies(
            cookie_url, true,
            new ProfileCookieVisitor(this, tab.id, cookie_name,
                                     ExpectedCookieValue(tab.id)));
        if (!accepted) {
          cookie_test_failed_ = true;
          WriteSmokeTrace(profile_root_,
                          "profile-cookie-visit-request-rejected-" +
                              std::to_string(tab.id));
        } else {
          WriteSmokeTrace(profile_root_,
                          "profile-cookie-visit-request-accepted-" +
                              std::to_string(tab.id));
        }
      }
      return;
    }

    // Ordinary interactive runs do not execute the CI-only cookie probe.
    cookie_flow_complete_ = true;
    CreateBrowserViewsWhenContextsReady();
  }

  void FlushProfileCookieStores() {
    for (auto& tab : tabs_) {
      if (!tab.cookie_manager->FlushStore(
              new ProfileCookieFlushCallback(this, tab.id))) {
        cookie_test_failed_ = true;
        WriteSmokeTrace(profile_root_,
                        "profile-cookie-flush-request-rejected-" +
                            std::to_string(tab.id));
      }
    }
  }

  void CreateProfileTab(int id, const std::wstring& name) {
    CEF_REQUIRE_UI_THREAD();

    const std::filesystem::path profile_path =
        std::filesystem::path(profile_root_) /
        (L"account-" + std::to_wstring(id));
    std::error_code error;
    std::filesystem::create_directories(profile_path, error);
    if (error) {
      WriteSmokeTrace(profile_root_,
                      "profile-directory-create-failed-" +
                          std::to_string(id));
      return;
    }

    Tab tab;
    tab.id = id;
    tab.name = name;
    tab.tab_button = CreateButton(name, kProfileButtonIdBase + id);
    tabs_.push_back(std::move(tab));

    // Register the profile before creating its context so even an immediate
    // initialization callback can find its owning tab.
    Tab& stored_tab = tabs_.back();
    stored_tab.request_context_handler =
        new ProfileRequestContextHandler(this, id);

    CefRequestContextSettings context_settings;
    CefString(&context_settings.cache_path) = profile_path.wstring();
    context_settings.persist_session_cookies = true;

    stored_tab.request_context = CefRequestContext::CreateContext(
        context_settings, stored_tab.request_context_handler);
    if (!stored_tab.request_context) {
      WriteSmokeTrace(profile_root_,
                      "profile-request-context-create-failed-" +
                          std::to_string(id));
      tabs_.pop_back();
    }
  }

  bool AreReadyProfileContextsIsolated() const {
    size_t ready_count = 0;
    for (size_t i = 0; i < tabs_.size(); ++i) {
      if (!tabs_[i].request_context_ready || !tabs_[i].request_context) {
        continue;
      }
      ++ready_count;
      for (size_t j = 0; j < i; ++j) {
        if (!tabs_[j].request_context_ready || !tabs_[j].request_context) {
          continue;
        }
        if (tabs_[i].request_context->IsSame(tabs_[j].request_context) ||
            tabs_[i].request_context->IsSharingWith(tabs_[j].request_context)) {
          WriteSmokeTrace(profile_root_,
                          "profile-contexts-sharing-" +
                              std::to_string(tabs_[j].id) + "-" +
                              std::to_string(tabs_[i].id));
          return false;
        }
      }
    }
    return ready_count >= 2;
  }

  bool AreAllProfileContextsReady() const {
    if (tabs_.empty()) {
      return false;
    }
    for (const auto& tab : tabs_) {
      if (!tab.request_context_ready || !tab.request_context) {
        return false;
      }
    }
    return true;
  }

  bool IsDynamicTabsSmokeTestEnabled() const {
    wchar_t dynamic_flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_SMOKE_DYNAMIC_TABS", dynamic_flag,
        static_cast<DWORD>(sizeof(dynamic_flag) / sizeof(dynamic_flag[0])));
    return length == 1 && dynamic_flag[0] == L'1';
  }

  void AddProfileTab() {
    CEF_REQUIRE_UI_THREAD();
    if (!tabs_bar_) {
      return;
    }

    const int profile_id = next_profile_id_;
    const std::wstring name = L"Аккаунт " + std::to_wstring(profile_id);
    const size_t previous_size = tabs_.size();
    CreateProfileTab(profile_id, name);
    if (tabs_.size() != previous_size + 1) {
      WriteSmokeTrace(profile_root_,
                      "profile-tab-add-failed-" +
                          std::to_string(profile_id));
      return;
    }
    ++next_profile_id_;

    Tab& tab = tabs_.back();
    tab.activate_when_ready = true;
    tabs_bar_->AddChildView(tab.tab_button);
    browser_views_created_ = false;
    tabs_bar_->Layout();
    WriteSmokeTrace(profile_root_,
                    "profile-tab-added-" + std::to_string(profile_id));
  }

  void CreateBrowserViewsWhenContextsReady() {
    CEF_REQUIRE_UI_THREAD();
    if (tabs_.size() < 2 || !tabs_[0].request_context_ready ||
        !tabs_[1].request_context_ready || !content_panel_) {
      return;
    }

    if (!AreReadyProfileContextsIsolated()) {
      profile_contexts_isolated_ = false;
      WriteSmokeTrace(profile_root_, "profile-request-contexts-not-isolated");
      OutputDebugStringW(
          L"AI Browser: CEF account contexts are not independently isolated.\\n");
      return;
    }

    profile_contexts_isolated_ = true;
    if (!profile_isolation_checked_) {
      profile_isolation_checked_ = true;
      WriteSmokeTrace(profile_root_, "profile-request-contexts-isolated");
    }

    if (AreAllProfileContextsReady()) {
      WriteSmokeTrace(profile_root_,
                      "profile-request-contexts-isolated-all-" +
                          std::to_string(tabs_.size()));
    }

    if (IsSmokeTestEnabled() && !cookie_flow_complete_) {
      if (!cookie_managers_requested_) {
        // The cookie persistence probe intentionally targets the two seed
        // profiles. Additional profiles are created after this test completes.
        if (tabs_.size() != 2) {
          return;
        }
        cookie_managers_requested_ = true;
        for (auto& tab : tabs_) {
          tab.cookie_manager = tab.request_context->GetCookieManager(
              new ProfileCookieManagerReadyCallback(this, tab.id));
          if (!tab.cookie_manager) {
            cookie_test_failed_ = true;
            WriteSmokeTrace(profile_root_,
                            "profile-cookie-manager-create-failed-" +
                                std::to_string(tab.id));
            return;
          }
        }
      }
      StartCookiePersistenceTestIfReady();
      if (!cookie_flow_complete_ || cookie_test_failed_) {
        return;
      }
    } else if (!IsSmokeTestEnabled()) {
      cookie_flow_complete_ = true;
    }

    CefBrowserSettings browser_settings;
    const CefString initial_url = L"about:blank";
    int activation_index = -1;
    bool created_any_browser_view = false;

    for (size_t i = 0; i < tabs_.size(); ++i) {
      auto& tab = tabs_[i];
      if (!tab.request_context_ready || tab.browser_view) {
        continue;
      }

      tab.browser_view = CefBrowserView::CreateBrowserView(
          this, initial_url, browser_settings, nullptr, tab.request_context, this);
      if (!tab.browser_view) {
        WriteSmokeTrace(profile_root_,
                        "profile-browser-view-create-failed-" +
                            std::to_string(tab.id));
        return;
      }

      content_panel_->AddChildView(tab.browser_view);
      created_any_browser_view = true;
      if (tab.activate_when_ready) {
        activation_index = static_cast<int>(i);
        tab.activate_when_ready = false;
      }
    }

    if (tabs_[0].browser_view && tabs_[1].browser_view &&
        !initial_pair_views_created_) {
      initial_pair_views_created_ = true;
      WriteSmokeTrace(profile_root_, "both-profile-browser-views-created");
    }

    browser_views_created_ = true;
    for (const auto& tab : tabs_) {
      if (!tab.request_context_ready || !tab.browser_view) {
        browser_views_created_ = false;
        break;
      }
    }

    if (created_any_browser_view) {
      content_panel_->Layout();
      if (root_panel_) {
        root_panel_->Layout();
      }
    }

    if (activation_index >= 0) {
      ActivateTab(activation_index);
    } else if (active_tab_index_ < 0 ||
               active_tab_index_ >= static_cast<int>(tabs_.size()) ||
               !tabs_[active_tab_index_].browser_view) {
      ActivateTab(0);
    } else if (created_any_browser_view) {
      ActivateTab(active_tab_index_);
    }

    if (IsSmokeTestEnabled() && IsDynamicTabsSmokeTestEnabled() &&
        !dynamic_smoke_profile_added_ && initial_pair_views_created_ &&
        tabs_.size() == 2) {
      dynamic_smoke_profile_added_ = true;
      AddProfileTab();
    }

    WriteSmokeReadyMarker();
  }


  void WriteSmokeReadyMarker() {
    if (smoke_marker_written_) {
      return;
    }

    wchar_t smoke_flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_SMOKE_TEST", smoke_flag,
        static_cast<DWORD>(sizeof(smoke_flag) / sizeof(smoke_flag[0])));
    if (length != 1 || smoke_flag[0] != L'1') {
      return;
    }

    const size_t expected_tab_count =
        IsDynamicTabsSmokeTestEnabled() ? 3u : 2u;
    if (!profile_contexts_isolated_ || tabs_.size() != expected_tab_count ||
        created_browser_count_ < tabs_.size() || !browser_views_created_ ||
        !cookie_flow_complete_ || cookie_test_failed_) {
      return;
    }

    const std::filesystem::path marker_path =
        std::filesystem::path(profile_root_) / L"cef-smoke.ready";
    std::ofstream marker(marker_path, std::ios::binary | std::ios::trunc);
    if (marker) {
      marker << "Both independent CEF browser contexts were created.\n";
      marker.flush();
      smoke_marker_written_ = marker.good();

      // CI persistence tests must close CEF normally so Chromium can complete
      // its profile shutdown before the next process opens the same stores.
      wchar_t exit_flag[8] = {};
      const DWORD exit_length = GetEnvironmentVariableW(
          L"AI_BROWSER_CEF_SMOKE_EXIT_ON_READY", exit_flag,
          static_cast<DWORD>(sizeof(exit_flag) / sizeof(exit_flag[0])));
      if (smoke_marker_written_ && exit_length == 1 &&
          exit_flag[0] == L'1') {
        if (window_) {
          WriteSmokeTrace(profile_root_,
                          "smoke-ready-window-close-requested");
          window_->Close();
        } else {
          WriteSmokeTrace(profile_root_,
                          "smoke-ready-window-not-available");
        }
      }
    }
  }

  int FindTab(CefRefPtr<CefBrowser> browser) const {
    if (!browser) {
      return -1;
    }
    for (size_t i = 0; i < tabs_.size(); ++i) {
      const auto candidate = tabs_[i].browser_view
                                 ? tabs_[i].browser_view->GetBrowser()
                                 : nullptr;
      if (candidate && candidate->IsSame(browser)) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  void ActivateTab(int index) {
    CEF_REQUIRE_UI_THREAD();
    if (index < 0 || index >= static_cast<int>(tabs_.size())) {
      return;
    }

    if (!tabs_[index].browser_view) {
      return;
    }

    active_tab_index_ = index;
    for (size_t i = 0; i < tabs_.size(); ++i) {
      const bool active = static_cast<int>(i) == active_tab_index_;
      if (tabs_[i].browser_view) {
        tabs_[i].browser_view->SetVisible(active);
      }
      tabs_[i].tab_button->SetState(active ? CEF_BUTTON_STATE_PRESSED
                                           : CEF_BUTTON_STATE_NORMAL);
    }

    const auto browser = tabs_[active_tab_index_].browser_view->GetBrowser();
    if (browser) {
      address_field_->SetText(browser->GetMainFrame()->GetURL());
      browser->GetHost()->SetFocus(true);
    } else {
      address_field_->SetText(L"");
    }
    UpdateNavigationButtons();
    if (content_panel_) {
      content_panel_->Layout();
    }
  }

  void NavigateAddress() {
    CEF_REQUIRE_UI_THREAD();
    if (active_tab_index_ < 0 ||
        active_tab_index_ >= static_cast<int>(tabs_.size()) ||
        !address_field_) {
      return;
    }

    std::wstring value = address_field_->GetText().ToWString();
    if (value.empty()) {
      return;
    }

    if (value.find(L"://") == std::wstring::npos) {
      value = L"https://" + value;
    }
    if (value.rfind(L"https://", 0) != 0 &&
        value.rfind(L"http://", 0) != 0) {
      return;
    }

    const auto browser = tabs_[active_tab_index_].browser_view->GetBrowser();
    if (browser) {
      browser->GetMainFrame()->LoadURL(value);
    }
  }

  void NavigateHistory(int direction) {
    CEF_REQUIRE_UI_THREAD();
    const auto browser = ActiveBrowser();
    if (!browser) {
      return;
    }
    if (direction < 0 && browser->CanGoBack()) {
      browser->GoBack();
    } else if (direction > 0 && browser->CanGoForward()) {
      browser->GoForward();
    }
  }

  void ReloadActiveTab() {
    CEF_REQUIRE_UI_THREAD();
    const auto browser = ActiveBrowser();
    if (browser) {
      browser->Reload();
    }
  }

  CefRefPtr<CefBrowser> ActiveBrowser() const {
    if (active_tab_index_ < 0 ||
        active_tab_index_ >= static_cast<int>(tabs_.size()) ||
        !tabs_[active_tab_index_].browser_view) {
      return nullptr;
    }
    return tabs_[active_tab_index_].browser_view->GetBrowser();
  }

  void UpdateNavigationButtons() {
    const auto browser = ActiveBrowser();
    if (back_button_) {
      back_button_->SetEnabled(browser && browser->CanGoBack());
    }
    if (forward_button_) {
      forward_button_->SetEnabled(browser && browser->CanGoForward());
    }
    if (reload_button_) {
      reload_button_->SetEnabled(browser != nullptr);
    }
  }

  const std::wstring profile_root_;
  int active_tab_index_ = 0;
  size_t created_browser_count_ = 0;
  bool profile_contexts_isolated_ = false;
  bool profile_isolation_checked_ = false;
  bool cookie_managers_requested_ = false;
  bool cookie_test_started_ = false;
  bool cookie_flow_complete_ = false;
  bool cookie_test_failed_ = false;
  bool browser_views_created_ = false;
  bool initial_pair_views_created_ = false;
  bool dynamic_smoke_profile_added_ = false;
  bool smoke_marker_written_ = false;
  int next_profile_id_ = 3;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefPanel> root_panel_;
  CefRefPtr<CefPanel> tabs_bar_;
  CefRefPtr<CefPanel> navigation_bar_;
  CefRefPtr<CefPanel> content_panel_;
  CefRefPtr<CefLabelButton> back_button_;
  CefRefPtr<CefLabelButton> forward_button_;
  CefRefPtr<CefLabelButton> reload_button_;
  CefRefPtr<CefLabelButton> go_button_;
  CefRefPtr<CefTextfield> address_field_;
  CefRefPtr<CefLabelButton> new_profile_button_;
  std::vector<Tab> tabs_;

  IMPLEMENT_REFCOUNTING(BrowserWindow);
};

void ProfileRequestContextHandler::OnRequestContextInitialized(
    CefRefPtr<CefRequestContext> request_context) {
  // CEF guarantees this callback runs on the browser-process UI thread.
  owner_->OnProfileRequestContextInitialized(profile_id_, request_context);
}

void ProfileCookieManagerReadyCallback::OnComplete() {
  owner_->OnProfileCookieManagerReady(profile_id_);
}

void ProfileCookieSetCallback::OnComplete(bool success) {
  owner_->OnProfileCookieSet(profile_id_, success);
}

void ProfileCookieFlushCallback::OnComplete() {
  owner_->OnProfileCookieFlushed(profile_id_);
}

bool ProfileCookieVisitor::Visit(const CefCookie& cookie,
                                 int count,
                                 int total,
                                 bool& delete_cookie) {
  delete_cookie = false;
  if (CefString(&cookie.name).ToString() == expected_name_ &&
      CefString(&cookie.value).ToString() == expected_value_) {
    found_ = true;
  }
  if (total > 0 && count + 1 >= total) {
    owner_->OnProfileCookieVisited(profile_id_, found_);
  }
  return true;
}

}  // namespace

SimpleApp::SimpleApp(std::wstring profile_root)
    : profile_root_(std::move(profile_root)) {}

void SimpleApp::OnContextInitialized() {
  CEF_REQUIRE_UI_THREAD();
  WriteSmokeTrace(profile_root_, "cef-context-initialized");

  auto browser_window = new BrowserWindow(profile_root_);
  default_client_ = browser_window;
  browser_window->Create();
}

CefRefPtr<CefClient> SimpleApp::GetDefaultClient() {
  return default_client_;
}
