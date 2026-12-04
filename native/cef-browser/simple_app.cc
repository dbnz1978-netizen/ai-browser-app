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

constexpr int kAccountOneId = 1;
constexpr int kAccountTwoId = 2;
constexpr int kBackButtonId = 10;
constexpr int kForwardButtonId = 11;
constexpr int kReloadButtonId = 12;
constexpr int kGoButtonId = 13;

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

    switch (button->GetID()) {
      case kAccountOneId:
        ActivateTab(0);
        break;
      case kAccountTwoId:
        ActivateTab(1);
        break;
      case kBackButtonId:
        NavigateHistory(-1);
        break;
      case kForwardButtonId:
        NavigateHistory(1);
        break;
      case kReloadButtonId:
        ReloadActiveTab();
        break;
      case kGoButtonId:
        NavigateAddress();
        break;
      default:
        break;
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

    const std::wstring name = index == 0 ? L"Аккаунт 1" : L"Аккаунт 2";
    const std::wstring page_title = title.ToWString();
    CefString label = name + L" — " + page_title.substr(0, 36);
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

  void OnProfileRequestContextInitialized(
      int profile_id,
      CefRefPtr<CefRequestContext> request_context) {
    CEF_REQUIRE_UI_THREAD();

    auto it = std::find_if(tabs_.begin(), tabs_.end(),
                           [profile_id](const Tab& tab) {
                             return tab.id == profile_id;
                           });
    if (it == tabs_.end()) {
      return;
    }

    if (!request_context || !it->request_context ||
        !it->request_context->IsSame(request_context)) {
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
    bool request_context_ready = false;
    CefRefPtr<CefRequestContext> request_context;
    CefRefPtr<ProfileRequestContextHandler> request_context_handler;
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

  void CreateProfileTab(int id, const std::wstring& name) {
    CEF_REQUIRE_UI_THREAD();

    const std::filesystem::path profile_path =
        std::filesystem::path(profile_root_) /
        (id == 1 ? L"account-1" : L"account-2");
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
    tab.tab_button =
        CreateButton(name, id == 1 ? kAccountOneId : kAccountTwoId);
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

  void CreateBrowserViewsWhenContextsReady() {
    CEF_REQUIRE_UI_THREAD();
    if (browser_views_created_ || tabs_.size() != 2 ||
        !tabs_[0].request_context_ready || !tabs_[1].request_context_ready ||
        !content_panel_) {
      return;
    }

    const auto first_context = tabs_[0].request_context;
    const auto second_context = tabs_[1].request_context;
    profile_contexts_isolated_ =
        first_context && second_context &&
        !first_context->IsSame(second_context) &&
        !first_context->IsSharingWith(second_context);
    WriteSmokeTrace(profile_root_,
                    profile_contexts_isolated_
                        ? "profile-request-contexts-isolated"
                        : "profile-request-contexts-not-isolated");
    if (!profile_contexts_isolated_) {
      OutputDebugStringW(
          L"AI Browser: CEF account contexts are not independently isolated.\\n");
      return;
    }

    CefBrowserSettings browser_settings;
    const CefString initial_url = L"about:blank";
    for (auto& tab : tabs_) {
      tab.browser_view = CefBrowserView::CreateBrowserView(
          this, initial_url, browser_settings, nullptr, tab.request_context, this);
      if (!tab.browser_view) {
        WriteSmokeTrace(profile_root_,
                        "profile-browser-view-create-failed-" +
                            std::to_string(tab.id));
        for (auto& reset_tab : tabs_) {
          reset_tab.browser_view = nullptr;
        }
        return;
      }
    }

    for (auto& tab : tabs_) {
      content_panel_->AddChildView(tab.browser_view);
    }
    browser_views_created_ = true;
    WriteSmokeTrace(profile_root_, "both-profile-browser-views-created");

    content_panel_->Layout();
    if (root_panel_) {
      root_panel_->Layout();
    }
    ActivateTab(0);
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

    if (!profile_contexts_isolated_ || tabs_.size() != 2 ||
        created_browser_count_ < tabs_.size()) {
      return;
    }

    const std::filesystem::path marker_path =
        std::filesystem::path(profile_root_) / L"cef-smoke.ready";
    std::ofstream marker(marker_path, std::ios::binary | std::ios::trunc);
    if (marker) {
      marker << "Both independent CEF browser contexts were created.\n";
      marker.flush();
      smoke_marker_written_ = marker.good();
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
  bool browser_views_created_ = false;
  bool smoke_marker_written_ = false;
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
  std::vector<Tab> tabs_;

  IMPLEMENT_REFCOUNTING(BrowserWindow);
};

}  // namespace

void ProfileRequestContextHandler::OnRequestContextInitialized(
    CefRefPtr<CefRequestContext> request_context) {
  // CEF guarantees this callback runs on the browser-process UI thread.
  owner_->OnProfileRequestContextInitialized(profile_id_, request_context);
}

SimpleApp::SimpleApp(std::wstring profile_root)
    : profile_root_(std::move(profile_root)) {}

void SimpleApp::OnBeforeCommandLineProcessing(
    const CefString& process_type,
    CefRefPtr<CefCommandLine> command_line) {
  if (process_type.empty() && command_line) {
    // CEF 158 Alloy mode requires explicit Views opt-in for cefsimple-based
    // applications. The browser UI itself remains an Alloy Views interface.
    command_line->AppendSwitch("use-views");
  }
}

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
