// Copyright (c) 2026 OpenAI. All rights reserved.
// CEF is distributed under the BSD-style license from the upstream project.

#include "tests/cefsimple/simple_app.h"

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <stdexcept>
#include <utility>
#include <vector>

#include <windows.h>
#include <shellapi.h>

#pragma comment(lib, "Shell32.lib")

#include "include/cef_browser.h"
#include "include/cef_callback.h"
#include "include/cef_cookie.h"
#include "include/cef_download_handler.h"
#include "include/cef_dialog_handler.h"
#include "include/cef_parser.h"
#include "include/cef_request_context.h"
#include "include/cef_values.h"
#include "include/cef_request_context_handler.h"
#include "include/cef_task.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_fill_layout.h"
#include "include/views/cef_button.h"
#include "include/views/cef_label_button.h"
#include "include/views/cef_panel.h"
#include "include/views/cef_textfield.h"
#include "include/views/cef_scroll_view.h"
#include "include/views/cef_window.h"
#include "include/internal/cef_types_wrappers.h"
#include "include/wrapper/cef_helpers.h"

namespace {

constexpr int kTabsBarId = 100;
constexpr int kNavigationBarId = 101;
constexpr int kContentPanelId = 102;
constexpr int kAddressFieldId = 103;
constexpr int kProfileSearchPanelId = 104;
constexpr int kProfileEditorPanelId = 105;
constexpr int kProfileSearchFieldId = 106;
constexpr int kProfileNameFieldId = 107;
constexpr int kProfileDescriptionFieldId = 108;
constexpr int kDownloadsPanelId = 109;
constexpr int kDownloadsHeaderPanelId = 110;
constexpr int kDownloadsScrollViewId = 111;
constexpr int kDownloadsListPanelId = 112;
constexpr int kDownloadsTitleFieldId = 113;
constexpr int kDownloadsEmptyFieldId = 114;
constexpr int kDownloadRowPanelId = 115;

constexpr int kBackButtonId = 10;
constexpr int kForwardButtonId = 11;
constexpr int kReloadButtonId = 12;
constexpr int kGoButtonId = 13;
constexpr int kAddProfileButtonId = 14;
constexpr int kProfileFindButtonId = 15;
constexpr int kProfileClearSearchButtonId = 16;
constexpr int kProfileColorButtonId = 17;
constexpr int kProfileSaveButtonId = 18;
constexpr int kProfileButtonIdBase = 1000;
constexpr int kDownloadManagerButtonId = 19;
constexpr int kDownloadFolderButtonId = 20;
constexpr int kDownloadManagerCloseButtonId = 21;
constexpr int kClosePageButtonId = 22;
constexpr int kDownloadActionButtonIdBase = 20000;
constexpr int kDownloadInfoFieldIdBase = 40000;

constexpr int kProfileMetadataSchemaVersion = 1;
constexpr size_t kMaximumSavedProfiles = 128;
constexpr int kProfileColorPaletteSize = 6;
constexpr cef_color_t kProfileColors[kProfileColorPaletteSize] = {
    0xFF2563EB, 0xFF16A34A, 0xFFF59E0B,
    0xFF9333EA, 0xFFEF4444, 0xFF0D9488};
constexpr const wchar_t* kProfileColorNames[kProfileColorPaletteSize] = {
    L"Синий", L"Зелёный", L"Жёлтый",
    L"Фиолетовый", L"Красный", L"Бирюзовый"};

const std::wstring kProfileManagerSmokeName = L"Тестовый аккаунт 3";
const std::wstring kProfileManagerSmokeDescription =
    L"Менеджер профилей CEF поиск и описание";
constexpr int kProfileManagerSmokeColorIndex = 4;

struct ProfileMetadata {
  int id = 0;
  std::wstring name;
  std::wstring description;
  int color_index = 0;
};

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
    return CEF_RUNTIME_STYLE_CHROME;
  }

 private:
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefBrowserView> browser_view_;

  IMPLEMENT_REFCOUNTING(PopupWindowDelegate);
};

class BrowserWindow;

class ProfileViewLifecycleReopenTask final : public CefTask {
 public:
  ProfileViewLifecycleReopenTask(BrowserWindow* owner, int profile_id)
      : owner_(owner), profile_id_(profile_id) {}

  void Execute() override;

 private:
  BrowserWindow* const owner_;
  const int profile_id_;

  IMPLEMENT_REFCOUNTING(ProfileViewLifecycleReopenTask);
};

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

class PopupClickTask final : public CefTask {
 public:
  PopupClickTask(CefRefPtr<CefBrowser> browser,
                 std::filesystem::path profile_root,
                 int profile_id)
      : browser_(std::move(browser)),
        profile_root_(std::move(profile_root)),
        profile_id_(profile_id) {}

  void Execute() override {
    CEF_REQUIRE_UI_THREAD();
    const auto host = browser_ ? browser_->GetHost() : nullptr;
    if (!host) {
      WriteSmokeTrace(
          profile_root_,
          "profile-popup-click-host-unavailable-" +
              std::to_string(profile_id_));
      return;
    }

    CefMouseEvent click = {};
    click.x = 130;
    click.y = 75;
    if (!mouse_down_sent_) {
      host->SetFocus(true);
      host->SendMouseMoveEvent(click, false);
      host->SendMouseClickEvent(click, MBT_LEFT, false, 1);
      mouse_down_sent_ = true;
      if (!CefPostDelayedTask(TID_UI, this, 80)) {
        WriteSmokeTrace(
            profile_root_,
            "profile-popup-click-release-task-failed-" +
                std::to_string(profile_id_));
      }
      return;
    }

    host->SendMouseClickEvent(click, MBT_LEFT, true, 1);
    WriteSmokeTrace(
        profile_root_,
        "profile-popup-click-sent-" + std::to_string(profile_id_));
  }

 private:
  CefRefPtr<CefBrowser> browser_;
  const std::filesystem::path profile_root_;
  const int profile_id_;
  bool mouse_down_sent_ = false;

  IMPLEMENT_REFCOUNTING(PopupClickTask);
};

class FileUploadClickTask final : public CefTask {
 public:
  FileUploadClickTask(CefRefPtr<CefBrowser> browser,
                      std::filesystem::path profile_root,
                      int profile_id)
      : browser_(std::move(browser)),
        profile_root_(std::move(profile_root)),
        profile_id_(profile_id) {}

  void Execute() override {
    CEF_REQUIRE_UI_THREAD();
    const auto host = browser_ ? browser_->GetHost() : nullptr;
    if (!host) {
      WriteSmokeTrace(
          profile_root_,
          "profile-file-upload-click-host-unavailable-" +
              std::to_string(profile_id_));
      return;
    }

    CefMouseEvent click = {};
    click.x = 130;
    click.y = 75;
    if (!mouse_down_sent_) {
      host->SetFocus(true);
      host->SendMouseMoveEvent(click, false);
      host->SendMouseClickEvent(click, MBT_LEFT, false, 1);
      mouse_down_sent_ = true;
      if (!CefPostDelayedTask(TID_UI, this, 80)) {
        WriteSmokeTrace(
            profile_root_,
            "profile-file-upload-click-release-task-failed-" +
                std::to_string(profile_id_));
      }
      return;
    }

    host->SendMouseClickEvent(click, MBT_LEFT, true, 1);
    WriteSmokeTrace(
        profile_root_,
        "profile-file-upload-click-sent-" + std::to_string(profile_id_));
  }

 private:
  CefRefPtr<CefBrowser> browser_;
  const std::filesystem::path profile_root_;
  const int profile_id_;
  bool mouse_down_sent_ = false;

  IMPLEMENT_REFCOUNTING(FileUploadClickTask);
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
                            public CefLoadHandler,
                            public CefDownloadHandler,
                            public CefDialogHandler {
 public:
  explicit BrowserWindow(std::wstring profile_root)
      : profile_root_(std::move(profile_root)) {}

  void Create() {
    CEF_REQUIRE_UI_THREAD();
    WriteSmokeTrace(profile_root_, "browser-window-create-entered");

    root_panel_ = CefPanel::CreatePanel(this);
    tabs_bar_ = CefPanel::CreatePanel(this);
    profile_search_panel_ = CefPanel::CreatePanel(this);
    profile_editor_panel_ = CefPanel::CreatePanel(this);
    navigation_bar_ = CefPanel::CreatePanel(this);
    content_panel_ = CefPanel::CreatePanel(this);

    root_panel_->SetID(kRootPanelId);
    tabs_bar_->SetID(kTabsBarId);
    profile_search_panel_->SetID(kProfileSearchPanelId);
    profile_editor_panel_->SetID(kProfileEditorPanelId);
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
    profile_search_panel_->SetToBoxLayout(row_settings);
    profile_editor_panel_->SetToBoxLayout(row_settings);
    navigation_bar_->SetToBoxLayout(row_settings);
    content_panel_->SetToFillLayout();

    CefBoxLayoutSettings downloads_settings;
    downloads_settings.horizontal = false;
    downloads_settings.between_child_spacing = 4;
    downloads_settings.default_flex = 0;
    downloads_panel_ = CefPanel::CreatePanel(this);
    downloads_panel_->SetID(kDownloadsPanelId);
    downloads_panel_->SetToBoxLayout(downloads_settings);

    downloads_header_panel_ = CefPanel::CreatePanel(this);
    downloads_header_panel_->SetID(kDownloadsHeaderPanelId);
    downloads_header_panel_->SetToBoxLayout(row_settings);
    downloads_title_field_ = CefTextfield::CreateTextfield(this);
    downloads_title_field_->SetID(kDownloadsTitleFieldId);
    downloads_title_field_->SetReadOnly(true);
    downloads_title_field_->SetText(L"Загрузки");
    downloads_folder_button_ =
        CreateButton(L"Открыть папку", kDownloadFolderButtonId);
    downloads_close_button_ =
        CreateButton(L"Скрыть", kDownloadManagerCloseButtonId);
    downloads_header_panel_->AddChildView(downloads_title_field_);
    downloads_header_panel_->AddChildView(downloads_folder_button_);
    downloads_header_panel_->AddChildView(downloads_close_button_);
    const auto downloads_header_layout =
        downloads_header_panel_->GetLayout()->AsBoxLayout();
    if (downloads_header_layout) {
      downloads_header_layout->SetFlexForView(downloads_title_field_, 1);
    }

    downloads_scroll_view_ = CefScrollView::CreateScrollView(
        static_cast<CefViewDelegate*>(
            static_cast<CefWindowDelegate*>(this)));
    downloads_scroll_view_->SetID(kDownloadsScrollViewId);
    downloads_list_panel_ = CefPanel::CreatePanel(this);
    downloads_list_panel_->SetID(kDownloadsListPanelId);
    CefBoxLayoutSettings download_list_settings;
    download_list_settings.horizontal = false;
    download_list_settings.between_child_spacing = 4;
    download_list_settings.default_flex = 0;
    downloads_list_panel_->SetToBoxLayout(download_list_settings);
    downloads_empty_field_ = CefTextfield::CreateTextfield(this);
    downloads_empty_field_->SetID(kDownloadsEmptyFieldId);
    downloads_empty_field_->SetReadOnly(true);
    downloads_empty_field_->SetText(L"Здесь будут отображаться скачиваемые файлы");
    downloads_list_panel_->AddChildView(downloads_empty_field_);
    downloads_list_panel_->SetBounds(CefRect(0, 0, 1160, 44));
    downloads_scroll_view_->SetContentView(downloads_list_panel_);
    downloads_panel_->AddChildView(downloads_header_panel_);
    downloads_panel_->AddChildView(downloads_scroll_view_);
    downloads_panel_->SetVisible(false);

    root_panel_->AddChildView(tabs_bar_);
    root_panel_->AddChildView(profile_search_panel_);
    root_panel_->AddChildView(profile_editor_panel_);
    root_panel_->AddChildView(navigation_bar_);
    root_panel_->AddChildView(downloads_panel_);
    root_panel_->AddChildView(content_panel_);
    root_layout->SetFlexForView(content_panel_, 1);

    profile_search_field_ = CreateProfileSearchField();
    profile_find_button_ = CreateButton(L"Найти", kProfileFindButtonId);
    profile_clear_search_button_ =
        CreateButton(L"Сбросить", kProfileClearSearchButtonId);
    profile_search_panel_->AddChildView(profile_search_field_);
    profile_search_panel_->AddChildView(profile_find_button_);
    profile_search_panel_->AddChildView(profile_clear_search_button_);
    const auto search_layout =
        profile_search_panel_->GetLayout()->AsBoxLayout();
    if (search_layout) {
      search_layout->SetFlexForView(profile_search_field_, 1);
    }

    profile_name_field_ = CefTextfield::CreateTextfield(this);
    profile_name_field_->SetID(kProfileNameFieldId);
    profile_name_field_->SetPlaceholderText(L"Название аккаунта");
    profile_description_field_ = CefTextfield::CreateTextfield(this);
    profile_description_field_->SetID(kProfileDescriptionFieldId);
    profile_description_field_->SetPlaceholderText(
        L"Описание — например, назначение или владелец");
    profile_color_button_ =
        CreateButton(L"Цвет: Синий", kProfileColorButtonId);
    profile_color_button_->SetMinimumSize(CefSize(142, 34));
    profile_save_button_ =
        CreateButton(L"Сохранить", kProfileSaveButtonId);
    profile_save_button_->SetMinimumSize(CefSize(144, 34));
    profile_editor_panel_->AddChildView(profile_name_field_);
    profile_editor_panel_->AddChildView(profile_description_field_);
    profile_editor_panel_->AddChildView(profile_color_button_);
    profile_editor_panel_->AddChildView(profile_save_button_);
    const auto editor_layout =
        profile_editor_panel_->GetLayout()->AsBoxLayout();
    if (editor_layout) {
      editor_layout->SetFlexForView(profile_description_field_, 1);
    }

    back_button_ = CreateButton(L"Назад", kBackButtonId);
    forward_button_ = CreateButton(L"Вперёд", kForwardButtonId);
    reload_button_ = CreateButton(L"Обновить", kReloadButtonId);
    address_field_ = CefTextfield::CreateTextfield(this);
    address_field_->SetID(kAddressFieldId);
    address_field_->SetPlaceholderText(L"Введите адрес сайта");
    go_button_ = CreateButton(L"Перейти", kGoButtonId);
    download_manager_button_ =
        CreateButton(L"Загрузки (0)", kDownloadManagerButtonId);
    download_manager_button_->SetMinimumSize(CefSize(112, 34));
    close_page_button_ = CreateButton(L"Закрыть страницу", kClosePageButtonId);
    close_page_button_->SetMinimumSize(CefSize(142, 34));

    navigation_bar_->AddChildView(back_button_);
    navigation_bar_->AddChildView(forward_button_);
    navigation_bar_->AddChildView(reload_button_);
    navigation_bar_->AddChildView(address_field_);
    navigation_bar_->AddChildView(go_button_);
    navigation_bar_->AddChildView(download_manager_button_);
    navigation_bar_->AddChildView(close_page_button_);

    const auto navigation_layout = navigation_bar_->GetLayout()->AsBoxLayout();
    if (navigation_layout) {
      navigation_layout->SetFlexForView(address_field_, 1);
    }
    WriteSmokeTrace(profile_root_, "download-manager-panel-initialized");

    // The persistent profile list is separate from the current browser
    // window. Each saved profile gets its own request context and storage path.
    active_tab_index_ = -1;
    LoadProfileMetadata();
    WriteSmokeTrace(profile_root_,
                    "profile-list-loaded-" +
                        std::to_string(profile_metadata_.size()));
    for (const auto& profile : profile_metadata_) {
      const size_t previous_size = tabs_.size();
      CreateProfileTab(profile);
      if (tabs_.size() != previous_size + 1) {
        profile_metadata_save_failed_ = true;
        continue;
      }
      if (profile_metadata_loaded_from_disk_) {
        WriteSmokeTrace(profile_root_,
                        "profile-tab-loaded-" + std::to_string(profile.id));
      }
    }

    if (!profile_metadata_loaded_from_disk_ ||
        profile_metadata_recovered_from_backup_) {
      if (!SaveProfileMetadata()) {
        profile_metadata_save_failed_ = true;
        WriteSmokeTrace(profile_root_, "profile-metadata-initial-save-failed");
      } else {
        WriteSmokeTrace(profile_root_, "profile-metadata-initialized");
      }
    }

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
  CefRefPtr<CefDownloadHandler> GetDownloadHandler() override {
    return this;
  }
  CefRefPtr<CefDialogHandler> GetDialogHandler() override {
    return this;
  }

  bool OnFileDialog(
      CefRefPtr<CefBrowser> browser,
      FileDialogMode mode,
      const CefString& title,
      const CefString& default_file_path,
      const std::vector<CefString>& accept_filters,
      const std::vector<CefString>& accept_extensions,
      const std::vector<CefString>& accept_descriptions,
      CefRefPtr<CefFileDialogCallback> callback) override {
    CEF_REQUIRE_UI_THREAD();
    WriteSmokeTrace(profile_root_, "file-dialog-request-received");
    UNREFERENCED_PARAMETER(title);
    UNREFERENCED_PARAMETER(default_file_path);
    UNREFERENCED_PARAMETER(accept_filters);
    UNREFERENCED_PARAMETER(accept_extensions);
    UNREFERENCED_PARAMETER(accept_descriptions);

    // In normal browser use, let CEF show the native Windows file picker.
    // CI uses one explicit, bounded fixture file to validate the upload path.
    if (!IsFileUploadTestEnabled()) {
      return false;
    }

    const auto fail_dialog = [this, callback](const char* reason) {
      file_upload_test_failed_ = true;
      WriteSmokeTrace(profile_root_, reason);
      if (callback) {
        callback->Cancel();
      }
      return true;
    };

    if (!callback) {
      return fail_dialog("file-dialog-test-callback-missing");
    }
    if (FindTab(browser) != 0 ||
        (mode != FILE_DIALOG_OPEN && mode != FILE_DIALOG_OPEN_MULTIPLE)) {
      return fail_dialog("file-dialog-test-request-rejected");
    }

    try {
      const auto selected_path = GetFileDialogTestPath();
      std::error_code error;
      if (selected_path.empty() || !selected_path.is_absolute() ||
          selected_path.filename() != L"upload-test.bin" ||
          !std::filesystem::is_regular_file(selected_path, error) || error) {
        return fail_dialog("file-dialog-test-path-invalid");
      }

      error.clear();
      const auto file_size = std::filesystem::file_size(selected_path, error);
      if (error || file_size == 0 || file_size > 4ULL * 1024ULL * 1024ULL) {
        return fail_dialog("file-dialog-test-file-size-invalid");
      }

      std::vector<CefString> selected_paths;
      selected_paths.emplace_back(selected_path.wstring());
      file_dialog_test_selected_ = true;
      callback->Continue(selected_paths);
      WriteSmokeTrace(profile_root_, "file-dialog-test-selected");
      return true;
    } catch (const std::exception&) {
      return fail_dialog("file-dialog-test-selection-error");
    }
  }

  bool CanDownload(CefRefPtr<CefBrowser> browser,
                   const CefString& url,
                   const CefString& request_method) override {
    CEF_REQUIRE_UI_THREAD();
    UNREFERENCED_PARAMETER(browser);
    UNREFERENCED_PARAMETER(url);
    UNREFERENCED_PARAMETER(request_method);
    return true;
  }

  bool OnBeforeDownload(
      CefRefPtr<CefBrowser> browser,
      CefRefPtr<CefDownloadItem> download_item,
      const CefString& suggested_name,
      CefRefPtr<CefBeforeDownloadCallback> callback) override {
    CEF_REQUIRE_UI_THREAD();
    UNREFERENCED_PARAMETER(browser);
    if (!callback || !download_item || !download_item->IsValid()) {
      if (IsDownloadTestEnabled()) {
        download_test_failed_ = true;
      }
      WriteSmokeTrace(profile_root_, "download-start-rejected-invalid-callback");
      return true;
    }

    if (IsDownloadControlsTestEnabled() &&
        download_controls_primary_id_ == 0) {
      download_controls_primary_id_ = download_item->GetId();
    }

    try {
      const auto download_root = GetDownloadRoot();
      std::filesystem::create_directories(download_root);
      const auto safe_name = SanitizeDownloadFileName(suggested_name);
      const auto target_path = GetUniqueDownloadPath(download_root, safe_name);

      // Alloy has no implicit download UI. Always select an explicit path and
      // continue the callback instead of relying on Chrome Runtime defaults.
      RegisterDownloadItem(download_item->GetId(), safe_name, target_path,
                           download_item->GetURL().ToWString());
      callback->Continue(target_path.wstring(), false);
      WriteSmokeTrace(
          profile_root_,
          "download-started-" + std::to_string(download_item->GetId()) +
              "-" + target_path.filename().string());
      if (window_) {
        window_->SetTitle(L"AI Browser — загрузка: " + safe_name);
      }
      return true;
    } catch (const std::exception& error) {
      if (IsDownloadTestEnabled()) {
        download_test_failed_ = true;
      }
      WriteSmokeTrace(
          profile_root_,
          std::string("download-target-error-") + error.what());
      // The callback is intentionally not executed; CEF cancels the download.
      return true;
    }
  }

  void OnDownloadUpdated(
      CefRefPtr<CefBrowser> browser,
      CefRefPtr<CefDownloadItem> download_item,
      CefRefPtr<CefDownloadItemCallback> callback) override {
    CEF_REQUIRE_UI_THREAD();
    if (!download_item || !download_item->IsValid()) {
      return;
    }

    const uint32_t download_id = download_item->GetId();
    // CEF may send an update before OnBeforeDownload. Identify the first
    // item as the primary smoke-test download as soon as it is observable.
    if (IsDownloadControlsTestEnabled() &&
        download_controls_primary_id_ == 0 &&
        !download_controls_test_started_) {
      download_controls_primary_id_ = download_id;
    }
    const std::wstring suggested_name =
        download_item->GetSuggestedFileName().ToWString();
    DownloadEntry* entry = EnsureDownloadEntry(
        download_id, suggested_name,
        download_item->GetFullPath().ToWString(),
        download_item->GetURL().ToWString());
    if (entry) {
      if (callback) {
        entry->callback = callback;
      }
      entry->name = suggested_name;
      const std::wstring current_path =
          download_item->GetFullPath().ToWString();
      if (!current_path.empty()) {
        entry->file_path = current_path;
      }
      entry->percent = download_item->GetPercentComplete();
      entry->received_bytes = download_item->GetReceivedBytes();
      entry->total_bytes = download_item->GetTotalBytes();
      entry->speed = download_item->GetCurrentSpeed();
      entry->paused = download_item->IsPaused();
      entry->completed = download_item->IsComplete();
      entry->canceled = download_item->IsCanceled();
      entry->interrupted = download_item->IsInterrupted();
      UpdateDownloadEntryRow(*entry);
    }
    if (download_item->IsCanceled()) {
      WriteSmokeTrace(profile_root_,
                      "download-canceled-" + std::to_string(download_id));
      if (entry) {
        entry->canceled = true;
        entry->paused = false;
        UpdateDownloadEntryRow(*entry);
      }
      if (IsDownloadControlsTestEnabled() &&
          download_id != download_controls_primary_id_) {
        if (download_controls_test_phase_ == 3) {
          download_controls_test_phase_ = 4;
          download_controls_test_completed_ = true;
          if (entry) {
            entry->callback = nullptr;
            UpdateDownloadEntryRow(*entry);
          }
          WriteSmokeTrace(profile_root_,
                          "download-manager-controls-cancelled");
          WriteSmokeTrace(profile_root_,
                          "download-manager-controls-verified");
          WriteSmokeReadyMarker();
        } else {
          download_controls_test_failed_ = true;
          WriteSmokeTrace(profile_root_,
                          "download-manager-controls-unexpected-cancel");
        }
      } else if (IsDownloadTestEnabled()) {
        download_test_failed_ = true;
      }
      if (entry && entry->completed) {
        entry->callback = nullptr;
        UpdateDownloadEntryRow(*entry);
      }
      return;
    }
    if (download_item->IsInterrupted()) {
      WriteSmokeTrace(profile_root_,
                      "download-interrupted-" + std::to_string(download_id));
      if (entry) {
        entry->interrupted = true;
        entry->paused = false;
        UpdateDownloadEntryRow(*entry);
      }
      if (IsDownloadControlsTestEnabled() &&
          download_id != download_controls_primary_id_) {
        download_controls_test_failed_ = true;
        WriteSmokeTrace(profile_root_,
                        "download-manager-controls-download-interrupted");
      } else if (IsDownloadTestEnabled()) {
        download_test_failed_ = true;
      }
      if (entry) {
        entry->callback = nullptr;
        UpdateDownloadEntryRow(*entry);
      }
      return;
    }

    if (download_item->IsComplete()) {
      const std::filesystem::path full_path(
          download_item->GetFullPath().ToWString());
      if (entry) {
        entry->completed = true;
        entry->paused = false;
        if (!full_path.empty()) {
          entry->file_path = full_path.wstring();
        }
        entry->percent = 100;
        entry->received_bytes = download_item->GetReceivedBytes();
        entry->total_bytes = download_item->GetTotalBytes();
        entry->speed = 0;
        entry->callback = nullptr;
        UpdateDownloadEntryRow(*entry);
      }
      WriteSmokeTrace(
          profile_root_,
          "download-completed-" + std::to_string(download_id) +
              "-" + full_path.filename().string());
      if (window_) {
        window_->SetTitle(L"AI Browser — загрузка завершена: " +
                          suggested_name);
      }
      if (IsDownloadTestEnabled() &&
          (download_controls_primary_id_ == 0 ||
           download_id == download_controls_primary_id_)) {
        const auto expected_path =
            (GetDownloadRoot() / L"download-payload.bin").lexically_normal();
        if (full_path.empty() ||
            full_path.lexically_normal() != expected_path) {
          download_test_failed_ = true;
          WriteSmokeTrace(profile_root_, "download-test-path-mismatch");
        } else {
          download_test_completed_ = true;
          WriteSmokeTrace(profile_root_, "download-test-completed");
          WriteSmokeReadyMarker();
        }
      }
      if (IsDownloadControlsTestEnabled() &&
          download_id != download_controls_primary_id_) {
        download_controls_test_failed_ = true;
        WriteSmokeTrace(profile_root_,
                        "download-manager-controls-unexpected-completion");
      }
      if (IsDownloadControlsTestEnabled() &&
          download_id == download_controls_primary_id_ &&
          !download_controls_test_started_) {
        download_controls_test_started_ = true;
        SetDownloadManagerVisible(true);
        if (downloads_folder_button_) {
          OnButtonPressed(downloads_folder_button_);
        } else {
          download_controls_test_failed_ = true;
          WriteSmokeTrace(profile_root_,
                          "download-manager-folder-button-missing");
        }
        if (entry && entry->open_button) {
          OnButtonPressed(entry->open_button);
        } else {
          download_controls_test_failed_ = true;
          WriteSmokeTrace(profile_root_,
                          "download-manager-open-file-button-missing");
        }
        if (browser && browser->GetHost()) {
          browser->GetHost()->StartDownload(GetDownloadControlsTestUrl());
          WriteSmokeTrace(profile_root_,
                          "download-manager-controls-secondary-requested");
        } else {
          download_controls_test_failed_ = true;
          WriteSmokeTrace(profile_root_,
                          "download-manager-controls-browser-unavailable");
        }
      }
      return;
    }

    AdvanceDownloadControlsSmokeTest(download_item, entry);
    const int percent = download_item->GetPercentComplete();
    if (entry) {
      entry->percent = percent;
      entry->received_bytes = download_item->GetReceivedBytes();
      entry->total_bytes = download_item->GetTotalBytes();
      entry->speed = download_item->GetCurrentSpeed();
      entry->paused = download_item->IsPaused();
      UpdateDownloadEntryRow(*entry);
    }
    if (window_ && percent >= 0) {
      window_->SetTitle(
          L"AI Browser — загрузка: " + suggested_name + L" (" +
          std::to_wstring(percent) + L"%)");
    }
    WriteSmokeTrace(
        profile_root_,
        "download-progress-" + std::to_string(download_id) +
            "-" + std::to_string(percent) + "-received-" +
            std::to_string(download_item->GetReceivedBytes()));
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
    profile_search_panel_ = nullptr;
    profile_editor_panel_ = nullptr;
    navigation_bar_ = nullptr;
    content_panel_ = nullptr;
    downloads_panel_ = nullptr;
    downloads_header_panel_ = nullptr;
    downloads_scroll_view_ = nullptr;
    downloads_list_panel_ = nullptr;
    downloads_title_field_ = nullptr;
    downloads_empty_field_ = nullptr;
    downloads_folder_button_ = nullptr;
    downloads_close_button_ = nullptr;
    download_manager_button_ = nullptr;
    close_page_button_ = nullptr;
    downloads_.clear();
    profile_search_field_ = nullptr;
    profile_find_button_ = nullptr;
    profile_clear_search_button_ = nullptr;
    profile_name_field_ = nullptr;
    profile_description_field_ = nullptr;
    profile_color_button_ = nullptr;
    profile_save_button_ = nullptr;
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
      case kProfileSearchPanelId:
      case kProfileEditorPanelId:
        return CefSize(1200, 42);
      case kNavigationBarId:
        return CefSize(1200, 48);
      case kAddressFieldId:
        return CefSize(560, 34);
      case kProfileSearchFieldId:
        return CefSize(420, 34);
      case kProfileNameFieldId:
        return CefSize(220, 34);
      case kProfileDescriptionFieldId:
        return CefSize(420, 34);
      case kContentPanelId:
        return CefSize(1200, 650);
      case kDownloadsPanelId:
        return CefSize(1200, 226);
      case kDownloadsHeaderPanelId:
        return CefSize(1200, 42);
      case kDownloadsScrollViewId:
        return CefSize(1200, 176);
      case kDownloadsTitleFieldId:
        return CefSize(480, 34);
      case kDownloadsEmptyFieldId:
        return CefSize(720, 36);
      case kDownloadRowPanelId:
        return CefSize(1160, 44);
      default:
        return CefSize(104, 34);
    }
  }

  cef_runtime_style_t GetWindowRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_CHROME;
  }

  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

  bool OnPopupBrowserViewCreated(
      CefRefPtr<CefBrowserView> browser_view,
      CefRefPtr<CefBrowserView> popup_browser_view,
      bool is_devtools) override {
    CEF_REQUIRE_UI_THREAD();
    if (!is_devtools && !GetPopupTestUrl().empty()) {
      const auto source_browser =
          browser_view ? browser_view->GetBrowser() : nullptr;
      const auto popup_browser =
          popup_browser_view ? popup_browser_view->GetBrowser() : nullptr;
      const int source_index = FindTab(source_browser);
      if (source_index < 0 || !popup_browser) {
        popup_test_failed_ = true;
        WriteSmokeTrace(profile_root_,
                        "profile-popup-source-or-target-browser-missing");
      } else {
        const auto source_context = tabs_[source_index].request_context;
        const auto popup_context = popup_browser->GetHost()->GetRequestContext();
        const bool popup_uses_alloy =
            popup_browser_view->GetRuntimeStyle() == CEF_RUNTIME_STYLE_ALLOY;
        const bool expected_source_profile =
            popup_waiting_profile_id_ == tabs_[source_index].id;
        if (!source_context || !popup_context ||
            !source_context->IsSame(popup_context) || !popup_uses_alloy ||
            !expected_source_profile) {
          popup_test_failed_ = true;
          WriteSmokeTrace(
              profile_root_,
              "profile-popup-browser-context-mismatch-" +
                  std::to_string(tabs_[source_index].id));
        } else {
          popup_browser_profiles_.push_back(
              {popup_browser->GetIdentifier(), tabs_[source_index].id});
          WriteSmokeTrace(
              profile_root_,
              "profile-popup-context-verified-" +
                  std::to_string(tabs_[source_index].id));
        }
      }
    }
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
      case kProfileFindButtonId:
        ApplyProfileFilter();
        return;
      case kProfileClearSearchButtonId:
        ClearProfileSearchField();
        ApplyProfileFilter();
        return;
      case kProfileColorButtonId:
        CycleProfileEditorColor();
        return;
      case kProfileSaveButtonId:
        SaveActiveProfile();
        return;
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
      case kDownloadManagerButtonId:
        ToggleDownloadManager();
        return;
      case kClosePageButtonId:
        CloseActiveProfileView();
        return;
      case kDownloadFolderButtonId:
        OpenDownloadFolder();
        return;
      case kDownloadManagerCloseButtonId:
        SetDownloadManagerVisible(false);
        return;
      default:
        break;
    }

    if (HandleDownloadButton(button_id)) {
      return;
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
    if (!textfield || event.type != KEYEVENT_RAWKEYDOWN ||
        event.windows_key_code != 0x0D) {
      return false;
    }
    if (textfield->GetID() == kAddressFieldId) {
      NavigateAddress();
      return true;
    }
    if (textfield->GetID() == kProfileSearchFieldId) {
      ApplyProfileFilter();
      return true;
    }
    if (textfield->GetID() == kProfileNameFieldId ||
        textfield->GetID() == kProfileDescriptionFieldId) {
      SaveActiveProfile();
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
      VerifyReopenedProfileViewIfNeeded(browser);
      RunProfileViewLifecycleSmokeTestIfReady();
      WriteSmokeReadyMarker();
    }
  }

  bool DoClose(CefRefPtr<CefBrowser> browser) override {
    CEF_REQUIRE_UI_THREAD();
    const int index = FindTab(browser);
    if (index < 0 || !content_panel_ || !tabs_[index].browser_view) {
      // Popups are hosted in their own top-level windows and must retain the
      // normal CEF close behavior.
      return false;
    }

    Tab& tab = tabs_[index];
    const int browser_id = browser->GetIdentifier();
    const int profile_id = tab.id;
    CefRefPtr<CefBrowserView> closing_view = tab.browser_view;

    closing_browser_profiles_.push_back({browser_id, profile_id});
    WriteSmokeTrace(profile_root_,
                    "profile-view-do-close-" + std::to_string(profile_id));

    // Remove only this BrowserView from the shared content panel. Keep the
    // persistent RequestContext and profile directory untouched. The local
    // reference is released when DoClose returns, allowing CEF 158 to finish
    // destroying this BrowserView without closing the parent window.
    content_panel_->RemoveChildView(closing_view);
    tab.browser_view = nullptr;
    tab.page_title.clear();
    RefreshTabButtonLabel(tab);
    browser_views_created_ = false;

    if (active_tab_index_ == index) {
      active_tab_index_ = -1;
      for (size_t i = 0; i < tabs_.size(); ++i) {
        if (static_cast<int>(i) != index && tabs_[i].browser_view &&
            tabs_[i].filtered_visible) {
          ActivateTab(static_cast<int>(i));
          break;
        }
      }
      if (active_tab_index_ < 0) {
        if (address_field_) {
          address_field_->SetText(L"");
        }
        UpdateNavigationButtons();
        UpdateProfileEditorFromActiveTab();
      }
    }

    content_panel_->Layout();
    if (root_panel_) {
      root_panel_->Layout();
    }
    return true;
  }

  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override {
    CEF_REQUIRE_UI_THREAD();
    if (!browser) {
      return;
    }

    const int browser_id = browser->GetIdentifier();
    const auto closing = std::find_if(
        closing_browser_profiles_.begin(), closing_browser_profiles_.end(),
        [browser_id](const std::pair<int, int>& item) {
          return item.first == browser_id;
        });
    if (closing == closing_browser_profiles_.end()) {
      return;
    }

    const int profile_id = closing->second;
    closing_browser_profiles_.erase(closing);
    WriteSmokeTrace(profile_root_,
                    "profile-view-before-close-" + std::to_string(profile_id));

    if (!IsProfileViewLifecycleSmokeTestEnabled() ||
        !profile_view_lifecycle_smoke_started_ ||
        profile_id != profile_view_lifecycle_profile_id_) {
      return;
    }

    bool another_profile_is_alive = false;
    for (const auto& tab : tabs_) {
      if (tab.id == profile_id || !tab.browser_view) {
        continue;
      }
      const auto other_browser = tab.browser_view->GetBrowser();
      if (other_browser && other_browser->IsValid()) {
        another_profile_is_alive = true;
        break;
      }
    }

    if (!window_ || !another_profile_is_alive) {
      profile_view_lifecycle_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_,
                      "profile-view-close-parent-or-other-account-lost");
      return;
    }

    profile_view_lifecycle_close_completed_ = true;
    WriteSmokeTrace(profile_root_,
                    "profile-view-other-account-still-open-" +
                        std::to_string(profile_id));

    if (!CefPostDelayedTask(
            TID_UI,
            new ProfileViewLifecycleReopenTask(this, profile_id), 100)) {
      profile_view_lifecycle_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-view-reopen-task-post-failed");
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

    tabs_[index].page_title = title.ToWString();
    RefreshTabButtonLabel(tabs_[index]);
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

  void OnLoadEnd(CefRefPtr<CefBrowser> browser,
                CefRefPtr<CefFrame> frame,
                int httpStatusCode) override {
    CEF_REQUIRE_UI_THREAD();
    if (!browser || !frame || !frame->IsMain()) {
      return;
    }

    const std::string popup_test_url = GetPopupTestUrl();
    if (!popup_test_url.empty()) {
      const std::string loaded_url = frame->GetURL().ToString();
      const int popup_profile_id = FindPopupProfileId(browser);
      if (popup_profile_id > 0) {
        const std::string expected_child =
            popup_test_url.substr(0, popup_test_url.find_last_of('/')) +
            "/popup-child.html?profile=" +
            std::to_string(popup_profile_id);
        if (httpStatusCode == 200 && loaded_url == expected_child) {
          WriteSmokeTrace(
              profile_root_,
              "profile-popup-loaded-" +
                  std::to_string(popup_profile_id) + "-http-200");
        } else {
          popup_test_failed_ = true;
          WriteSmokeTrace(
              profile_root_,
              "profile-popup-load-failed-" +
                  std::to_string(popup_profile_id) + "-http-" +
                  std::to_string(httpStatusCode) + "-url-" + loaded_url);
        }
        return;
      }

      const int index = FindTab(browser);
      if (index >= 0) {
        const int profile_id = tabs_[index].id;
        const std::string expected_parent =
            popup_test_url + "?profile=" + std::to_string(profile_id);
        if (loaded_url == expected_parent && httpStatusCode == 200) {
          tabs_[index].popup_parent_loaded = true;
          WriteSmokeTrace(
              profile_root_,
              "profile-popup-parent-loaded-" +
                  std::to_string(profile_id) + "-http-200");
          StartPopupSequenceIfReady();
        } else if (loaded_url.rfind(popup_test_url, 0) == 0) {
          popup_test_failed_ = true;
          WriteSmokeTrace(
              profile_root_,
              "profile-popup-parent-load-failed-" +
                  std::to_string(profile_id) + "-http-" +
                  std::to_string(httpStatusCode));
        }
        return;
      }
    }

    if (IsFileUploadTestEnabled()) {
      const int index = FindTab(browser);
      if (index == 0 && !file_upload_test_started_) {
        const std::string loaded_url = frame->GetURL().ToString();
        if (loaded_url == GetFileUploadTestUrl() && httpStatusCode == 200) {
          file_upload_test_started_ = true;
          ActivateTab(index);
          WriteSmokeTrace(
              profile_root_, "profile-file-upload-page-loaded-1-http-200");
          WriteSmokeTrace(
              profile_root_, "profile-file-upload-tab-activated-1");
          if (!CefPostDelayedTask(
                  TID_UI,
                  new FileUploadClickTask(browser, profile_root_, tabs_[index].id),
                  350)) {
            file_upload_test_failed_ = true;
            WriteSmokeTrace(profile_root_,
                            "profile-file-upload-click-task-post-failed");
            WriteSmokeReadyMarker();
          }
        } else if (loaded_url == GetFileUploadTestUrl()) {
          file_upload_test_failed_ = true;
          WriteSmokeTrace(
              profile_root_, "profile-file-upload-page-load-failed-http-" +
                                 std::to_string(httpStatusCode));
          WriteSmokeReadyMarker();
        }
      }
      return;
    }

    if (IsDownloadTestEnabled()) {
      const int index = FindTab(browser);
      if (index == 0 && !download_test_started_) {
        download_test_started_ = true;
        browser->GetHost()->StartDownload(GetDownloadTestUrl());
        WriteSmokeTrace(profile_root_, "profile-download-requested-1");
      }
      return;
    }

    if (GetNavigationTestUrl().empty()) {
      return;
    }
    const int index = FindTab(browser);
    if (index < 0 || index >= static_cast<int>(tabs_.size())) {
      WriteSmokeTrace(profile_root_,
                      "navigation-load-end-unmatched-browser-http-" +
                          std::to_string(httpStatusCode));
      return;
    }

    const std::string loaded_url = frame->GetURL().ToString();
    WriteSmokeTrace(
        profile_root_,
        "profile-navigation-loaded-" + std::to_string(tabs_[index].id) +
            "-http-" + std::to_string(httpStatusCode) + "-url-" +
            loaded_url);
  }
  bool OnConsoleMessage(CefRefPtr<CefBrowser> browser,
                        cef_log_severity_t level,
                        const CefString& message,
                        const CefString& source,
                        int line) override {
    CEF_REQUIRE_UI_THREAD();
    const std::string text = message.ToString();
    const std::string popup_prefix = "AI_BROWSER_POPUP_RESULT|";
    if (text.rfind(popup_prefix, 0) == 0) {
      const size_t profile_end = text.find('|', popup_prefix.size());
      const size_t origin_end =
          profile_end == std::string::npos
              ? std::string::npos
              : text.find('|', profile_end + 1);
      const int tab_index = FindTab(browser);
      int reported_profile_id = 0;
      try {
        if (profile_end == std::string::npos || origin_end == std::string::npos) {
          throw std::invalid_argument("malformed popup result");
        }
        reported_profile_id =
            std::stoi(text.substr(popup_prefix.size(),
                                 profile_end - popup_prefix.size()));
      } catch (...) {
        popup_test_failed_ = true;
        WriteSmokeTrace(profile_root_, "profile-popup-opener-result-malformed");
        return false;
      }

      const std::string origin =
          text.substr(profile_end + 1, origin_end - profile_end - 1);
      const std::string payload = text.substr(origin_end + 1);
      const bool correct_tab =
          tab_index >= 0 && tabs_[tab_index].id == reported_profile_id;
      const bool correct_origin =
          origin == "http://127.0.0.1:18766";
      const std::string expected_payload =
          popup_prefix + std::to_string(reported_profile_id);
      if (!correct_tab || !correct_origin || payload != expected_payload) {
        popup_test_failed_ = true;
        WriteSmokeTrace(
            profile_root_,
            "profile-popup-opener-result-context-mismatch-" +
                std::to_string(reported_profile_id));
      } else {
        WriteSmokeTrace(
            profile_root_,
            "profile-popup-opener-returned-" +
                std::to_string(reported_profile_id));
        CompletePopupSequenceForProfile(reported_profile_id);
      }
      return false;
    }

    const std::string upload_prefix = "AI_BROWSER_FILE_UPLOAD_RESULT|";
    if (text.rfind(upload_prefix, 0) == 0) {
      const size_t filename_end = text.find('|', upload_prefix.size());
      const int tab_index = FindTab(browser);
      const std::string uploaded_name =
          filename_end == std::string::npos
              ? std::string()
              : text.substr(upload_prefix.size(),
                            filename_end - upload_prefix.size());
      const std::string status_text =
          filename_end == std::string::npos
              ? std::string()
              : text.substr(filename_end + 1);
      int status_code = 0;
      try {
        status_code = std::stoi(status_text);
      } catch (...) {
        status_code = 0;
      }

      if (IsFileUploadTestEnabled() && tab_index == 0 &&
          file_dialog_test_selected_ && uploaded_name == "upload-test.bin" &&
          status_code == 200) {
        file_upload_test_completed_ = true;
        WriteSmokeTrace(profile_root_, "file-upload-test-completed");
      } else {
        file_upload_test_failed_ = true;
        WriteSmokeTrace(profile_root_, "file-upload-test-result-rejected");
      }
      WriteSmokeReadyMarker();
      return false;
    }

    const std::string upload_error_prefix = "AI_BROWSER_FILE_UPLOAD_ERROR|";
    if (text.rfind(upload_error_prefix, 0) == 0) {
      file_upload_test_failed_ = true;
      WriteSmokeTrace(profile_root_, "file-upload-test-page-error");
      WriteSmokeReadyMarker();
      return false;
    }

    const std::string prefix = "AI_BROWSER_STORAGE_RESULT|";
    if (text.rfind(prefix, 0) != 0) {
      return false;
    }

    const size_t profile_end = text.find('|', prefix.size());
    const size_t mode_end =
        profile_end == std::string::npos
            ? std::string::npos
            : text.find('|', profile_end + 1);
    const size_t result_end =
        mode_end == std::string::npos
            ? std::string::npos
            : text.find('|', mode_end + 1);
    if (profile_end == std::string::npos ||
        mode_end == std::string::npos ||
        result_end == std::string::npos) {
      profile_storage_test_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-storage-result-malformed");
      WriteSmokeReadyMarker();
      return false;
    }

    int reported_profile_id = 0;
    try {
      reported_profile_id =
          std::stoi(text.substr(prefix.size(), profile_end - prefix.size()));
    } catch (...) {
      profile_storage_test_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-storage-result-profile-id-invalid");
      WriteSmokeReadyMarker();
      return false;
    }

    const std::string reported_mode =
        text.substr(profile_end + 1, mode_end - profile_end - 1);
    const std::string result =
        text.substr(mode_end + 1, result_end - mode_end - 1);
    const std::string detail = text.substr(result_end + 1);
    const int tab_index = FindTab(browser);
    if (tab_index < 0 ||
        tabs_[tab_index].id != reported_profile_id ||
        reported_mode != GetStorageTestMode() ||
        (reported_mode != "write" && reported_mode != "verify")) {
      profile_storage_test_failed_ = true;
      WriteSmokeTrace(profile_root_,
                      "profile-storage-result-context-mismatch");
      WriteSmokeReadyMarker();
      return false;
    }

    Tab& tab = tabs_[tab_index];
    tab.storage_test_completed = true;
    tab.storage_test_succeeded = result == "OK";
    if (tab.storage_test_succeeded) {
      WriteSmokeTrace(
          profile_root_,
          "profile-storage-" + reported_mode + "-verified-" +
              std::to_string(reported_profile_id));
    } else {
      profile_storage_test_failed_ = true;
      WriteSmokeTrace(
          profile_root_,
          "profile-storage-" + reported_mode + "-failed-" +
              std::to_string(reported_profile_id) + "-" + detail);
    }
    WriteSmokeReadyMarker();
    return false;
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
    if (!tabs_.empty() &&
        std::all_of(tabs_.begin(), tabs_.end(),
                    [](const Tab& item) { return item.cookie_flush_completed; })) {
      cookie_flow_complete_ = true;
      WriteSmokeTrace(
          profile_root_,
          "cookie-write-flushed-" + std::to_string(tabs_.size()) + "-profiles");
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
    if (profile_view_lifecycle_cookie_visit_pending_ &&
        profile_id == profile_view_lifecycle_profile_id_) {
      profile_view_lifecycle_cookie_visit_pending_ = false;
      bool other_profiles_are_alive = false;
      for (const auto& other_tab : tabs_) {
        if (other_tab.id == profile_id || !other_tab.browser_view) {
          continue;
        }
        const auto other_browser = other_tab.browser_view->GetBrowser();
        if (other_browser && other_browser->IsValid()) {
          other_profiles_are_alive = true;
          break;
        }
      }

      if (found_expected_cookie && profile_view_lifecycle_reopen_context_verified_ &&
          other_profiles_are_alive && profile_view_lifecycle_close_completed_) {
        profile_view_lifecycle_smoke_completed_ = true;
        WriteSmokeTrace(profile_root_,
                        "profile-view-reopen-cookie-verified-" +
                            std::to_string(profile_id));
      } else {
        profile_view_lifecycle_smoke_failed_ = true;
        WriteSmokeTrace(profile_root_,
                        "profile-view-reopen-cookie-verification-failed-" +
                            std::to_string(profile_id));
      }
      WriteSmokeReadyMarker();
    }

    if (!tabs_.empty() &&
        std::all_of(tabs_.begin(), tabs_.end(),
                    [](const Tab& item) { return item.cookie_visit_completed; })) {
      cookie_test_failed_ = std::any_of(
          tabs_.begin(), tabs_.end(),
          [](const Tab& item) { return !item.cookie_operation_succeeded; });
      cookie_flow_complete_ = !cookie_test_failed_;
      WriteSmokeTrace(
          profile_root_,
          cookie_flow_complete_
              ? "cookie-persistence-verified-" +
                    std::to_string(tabs_.size()) + "-profiles"
              : "cookie-persistence-verification-failed");
      if (cookie_flow_complete_) {
        WriteSmokeTrace(profile_root_, "cookie-persistence-verified");
      }
      CreateBrowserViewsWhenContextsReady();
    }
  }

  void ReopenProfileViewForLifecycleSmoke(int profile_id) {
    CEF_REQUIRE_UI_THREAD();
    if (profile_view_lifecycle_smoke_failed_ ||
        !profile_view_lifecycle_close_completed_ ||
        profile_view_lifecycle_reopen_requested_) {
      return;
    }

    int index = -1;
    for (size_t i = 0; i < tabs_.size(); ++i) {
      if (tabs_[i].id == profile_id) {
        index = static_cast<int>(i);
        break;
      }
    }
    if (index < 0) {
      profile_view_lifecycle_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-view-reopen-profile-missing");
      return;
    }

    Tab& tab = tabs_[index];
    if (tab.browser_view || !tab.request_context ||
        !tab.request_context_ready || !profile_view_lifecycle_original_context_ ||
        !tab.request_context->IsSame(profile_view_lifecycle_original_context_)) {
      profile_view_lifecycle_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-view-reopen-context-not-preserved");
      return;
    }

    profile_view_lifecycle_reopen_requested_ = true;
    tab.activate_when_ready = true;
    WriteSmokeTrace(profile_root_,
                    "profile-view-reopen-requested-" + std::to_string(profile_id));
    CreateBrowserViewsWhenContextsReady();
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
  struct DownloadEntry {
    uint32_t id = 0;
    std::wstring name;
    std::wstring file_path;
    std::wstring url;
    int percent = -1;
    int64_t received_bytes = 0;
    int64_t total_bytes = -1;
    int64_t speed = 0;
    bool paused = false;
    bool completed = false;
    bool canceled = false;
    bool interrupted = false;
    bool ui_created = false;
    int pause_button_id = 0;
    int cancel_button_id = 0;
    int open_button_id = 0;
    CefRefPtr<CefDownloadItemCallback> callback;
    CefRefPtr<CefPanel> row_panel;
    CefRefPtr<CefTextfield> info_field;
    CefRefPtr<CefLabelButton> pause_button;
    CefRefPtr<CefLabelButton> cancel_button;
    CefRefPtr<CefLabelButton> open_button;
  };

  struct Tab {
    int id = 0;
    std::wstring name;
    std::wstring description;
    std::wstring page_title;
    int color_index = 0;
    bool filtered_visible = true;
    bool activate_when_ready = false;
    bool request_context_ready = false;
    bool cookie_manager_ready = false;
    bool cookie_set_completed = false;
    bool cookie_flush_completed = false;
    bool cookie_visit_completed = false;
    bool cookie_operation_succeeded = false;
    bool storage_test_completed = false;
    bool storage_test_succeeded = false;
    bool popup_parent_loaded = false;
    CefRefPtr<CefRequestContext> request_context;
    CefRefPtr<ProfileRequestContextHandler> request_context_handler;
    CefRefPtr<CefCookieManager> cookie_manager;
    CefRefPtr<CefBrowserView> browser_view;
    CefRefPtr<CefLabelButton> tab_button;
  };

  static constexpr int kRootPanelId = 99;

  void AdvanceDownloadControlsSmokeTest(
      CefRefPtr<CefDownloadItem> download_item,
      DownloadEntry* entry) {
    CEF_REQUIRE_UI_THREAD();
    if (!IsDownloadControlsTestEnabled() || !download_item ||
        !entry || entry->id == download_controls_primary_id_ ||
        download_controls_test_failed_ ||
        download_controls_test_completed_ || !entry->callback ||
        !download_item->IsInProgress()) {
      return;
    }

    if (download_controls_test_phase_ == 0 &&
        download_item->GetReceivedBytes() > 0 &&
        !download_item->IsPaused() && entry->pause_button) {
      download_controls_paused_bytes_ = download_item->GetReceivedBytes();
      download_controls_test_phase_ = 1;
      SetDownloadManagerVisible(true);
      OnButtonPressed(entry->pause_button);
      WriteSmokeTrace(profile_root_, "download-manager-controls-pause-requested");
      return;
    }

    if (download_controls_test_phase_ == 1 && download_item->IsPaused() &&
        entry->pause_button) {
      download_controls_test_phase_ = 2;
      WriteSmokeTrace(profile_root_, "download-manager-controls-paused");
      OnButtonPressed(entry->pause_button);
      WriteSmokeTrace(profile_root_, "download-manager-controls-resume-requested");
      return;
    }

    if (download_controls_test_phase_ == 2 &&
        !download_item->IsPaused() &&
        download_item->GetReceivedBytes() > download_controls_paused_bytes_ &&
        entry->cancel_button) {
      download_controls_test_phase_ = 3;
      WriteSmokeTrace(profile_root_, "download-manager-controls-resumed");
      OnButtonPressed(entry->cancel_button);
      WriteSmokeTrace(profile_root_, "download-manager-controls-cancel-requested");
    }
  }

  DownloadEntry* FindDownloadEntry(uint32_t download_id) {
    for (auto& entry : downloads_) {
      if (entry.id == download_id) {
        return &entry;
      }
    }
    return nullptr;
  }

  DownloadEntry* EnsureDownloadEntry(uint32_t download_id,
                                     const std::wstring& name,
                                     const std::wstring& file_path,
                                     const std::wstring& url) {
    DownloadEntry* existing = FindDownloadEntry(download_id);
    if (existing) {
      if (existing->name.empty()) {
        existing->name = name;
      }
      if (existing->file_path.empty()) {
        existing->file_path = file_path;
      }
      if (existing->url.empty()) {
        existing->url = url;
      }
      return existing;
    }

    DownloadEntry entry;
    entry.id = download_id;
    entry.name = name;
    entry.file_path = file_path;
    entry.url = url;
    entry.pause_button_id = next_download_control_id_++;
    entry.cancel_button_id = next_download_control_id_++;
    entry.open_button_id = next_download_control_id_++;
    downloads_.push_back(std::move(entry));
    DownloadEntry& stored = downloads_.back();
    CreateDownloadEntryRow(stored);
    WriteSmokeTrace(profile_root_,
                    "download-manager-entry-created-" +
                        std::to_string(download_id));
    UpdateDownloadManagerButtonLabel();
    return &stored;
  }

  void RegisterDownloadItem(uint32_t download_id,
                            const std::wstring& name,
                            const std::filesystem::path& file_path,
                            const std::wstring& url) {
    DownloadEntry* entry =
        EnsureDownloadEntry(download_id, name, file_path.wstring(), url);
    if (!entry) {
      return;
    }
    entry->name = name;
    entry->file_path = file_path.wstring();
    entry->url = url;
    UpdateDownloadEntryRow(*entry);
  }

  void CreateDownloadEntryRow(DownloadEntry& entry) {
    if (!downloads_list_panel_) {
      return;
    }
    if (downloads_empty_field_) {
      downloads_list_panel_->RemoveChildView(downloads_empty_field_);
      downloads_empty_field_ = nullptr;
    }

    CefBoxLayoutSettings row_settings;
    row_settings.horizontal = true;
    row_settings.between_child_spacing = 6;
    row_settings.default_flex = 0;
    entry.row_panel = CefPanel::CreatePanel(this);
    entry.row_panel->SetID(kDownloadRowPanelId);
    entry.row_panel->SetToBoxLayout(row_settings);
    entry.info_field = CefTextfield::CreateTextfield(this);
    entry.info_field->SetID(next_download_info_field_id_++);
    entry.info_field->SetReadOnly(true);
    entry.pause_button =
        CreateButton(L"Пауза", entry.pause_button_id);
    entry.cancel_button =
        CreateButton(L"Отмена", entry.cancel_button_id);
    entry.open_button =
        CreateButton(L"Открыть", entry.open_button_id);
    entry.row_panel->AddChildView(entry.info_field);
    entry.row_panel->AddChildView(entry.pause_button);
    entry.row_panel->AddChildView(entry.cancel_button);
    entry.row_panel->AddChildView(entry.open_button);
    const auto row_layout = entry.row_panel->GetLayout()->AsBoxLayout();
    if (row_layout) {
      row_layout->SetFlexForView(entry.info_field, 1);
    }
    downloads_list_panel_->AddChildView(entry.row_panel);
    entry.ui_created = true;
    UpdateDownloadsListBounds();
    WriteSmokeTrace(profile_root_,
                    "download-manager-row-rendered-" +
                        std::to_string(entry.id));
  }

  void UpdateDownloadsListBounds() {
    if (!downloads_list_panel_) {
      return;
    }
    const int row_count =
        std::max(1, static_cast<int>(downloads_.size()));
    downloads_list_panel_->SetBounds(
        CefRect(0, 0, 1160, row_count * 48));
    downloads_list_panel_->Layout();
    if (downloads_panel_) {
      downloads_panel_->Layout();
    }
    if (root_panel_) {
      root_panel_->Layout();
    }
  }

  static std::wstring FormatDownloadBytes(int64_t bytes) {
    if (bytes < 0) {
      return L"неизвестно";
    }
    if (bytes < 1024) {
      return std::to_wstring(bytes) + L" Б";
    }
    if (bytes < 1024 * 1024) {
      return std::to_wstring(bytes / 1024) + L" КБ";
    }
    if (bytes < 1024LL * 1024LL * 1024LL) {
      return std::to_wstring(bytes / (1024LL * 1024LL)) + L" МБ";
    }
    return std::to_wstring(bytes / (1024LL * 1024LL * 1024LL)) + L" ГБ";
  }

  void UpdateDownloadEntryRow(DownloadEntry& entry) {
    if (!entry.row_panel) {
      CreateDownloadEntryRow(entry);
    }
    std::wstring status = entry.name.empty() ? L"Файл" : entry.name;
    if (entry.canceled) {
      status = L"Отменено · " + status;
    } else if (entry.interrupted) {
      status = L"Прервано · " + status;
    } else if (entry.completed) {
      status = L"Готово · " + status + L" · " +
               FormatDownloadBytes(entry.received_bytes);
    } else if (entry.paused) {
      status = L"Пауза · " + status + L" · " +
               FormatDownloadBytes(entry.received_bytes);
    } else {
      status = L"Загрузка · " + status;
      if (entry.percent >= 0) {
        status += L" · " + std::to_wstring(entry.percent) + L"%";
      }
      status += L" · " + FormatDownloadBytes(entry.received_bytes) +
                L" / " + FormatDownloadBytes(entry.total_bytes);
      if (entry.speed > 0) {
        status += L" · " + FormatDownloadBytes(entry.speed) + L"/с";
      }
    }

    if (entry.info_field) {
      entry.info_field->SetText(status);
    }
    const bool finished =
        entry.completed || entry.canceled || entry.interrupted;
    if (entry.pause_button) {
      entry.pause_button->SetText(entry.paused ? L"Продолжить" : L"Пауза");
      entry.pause_button->SetEnabled(!finished && entry.callback != nullptr);
    }
    if (entry.cancel_button) {
      entry.cancel_button->SetEnabled(!finished && entry.callback != nullptr);
    }
    if (entry.open_button) {
      entry.open_button->SetEnabled(entry.completed &&
                                    !entry.file_path.empty());
    }
    UpdateDownloadManagerButtonLabel();
    if (downloads_list_panel_) {
      downloads_list_panel_->Layout();
    }
  }

  void UpdateDownloadManagerButtonLabel() {
    const std::wstring label =
        L"Загрузки (" + std::to_wstring(downloads_.size()) + L")";
    if (download_manager_button_) {
      download_manager_button_->SetText(label);
    }
    if (downloads_title_field_) {
      downloads_title_field_->SetText(label);
    }
  }

  void SetDownloadManagerVisible(bool visible) {
    if (!downloads_panel_) {
      return;
    }
    downloads_panel_->SetVisible(visible);
    if (root_panel_) {
      root_panel_->Layout();
    }
  }

  void ToggleDownloadManager() {
    if (downloads_panel_) {
      SetDownloadManagerVisible(!downloads_panel_->IsVisible());
    }
  }

  void OpenDownloadFolder() {
    try {
      const auto directory = GetDownloadRoot();
      std::filesystem::create_directories(directory);
      if (IsDownloadControlsTestEnabled()) {
        std::error_code error;
        if (std::filesystem::is_directory(directory, error) && !error) {
          WriteSmokeTrace(profile_root_,
                          "download-manager-folder-open-action-verified");
        } else {
          download_controls_test_failed_ = true;
          WriteSmokeTrace(profile_root_,
                          "download-manager-folder-open-action-failed");
        }
        return;
      }
      const HINSTANCE result = ShellExecuteW(
          nullptr, L"open", directory.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      if (reinterpret_cast<INT_PTR>(result) <= 32 && downloads_title_field_) {
        downloads_title_field_->SetText(L"Не удалось открыть папку загрузок");
      }
    } catch (const std::exception&) {
      if (downloads_title_field_) {
        downloads_title_field_->SetText(L"Ошибка доступа к папке загрузок");
      }
    }
  }

  void OpenDownloadedFile(const DownloadEntry& entry) {
    if (entry.file_path.empty()) {
      return;
    }
    std::error_code error;
    const std::filesystem::path path(entry.file_path);
    if (!std::filesystem::is_regular_file(path, error) || error) {
      if (IsDownloadControlsTestEnabled()) {
        download_controls_test_failed_ = true;
        WriteSmokeTrace(profile_root_,
                        "download-manager-open-file-action-failed");
      }
      if (entry.info_field) {
        entry.info_field->SetText(L"Файл больше не найден: " + entry.name);
      }
      return;
    }
    if (IsDownloadControlsTestEnabled()) {
      WriteSmokeTrace(profile_root_,
                      "download-manager-open-file-action-verified");
      return;
    }
    const HINSTANCE result = ShellExecuteW(
        nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(result) <= 32 && entry.info_field) {
      entry.info_field->SetText(L"Не удалось открыть файл: " + entry.name);
    }
  }

  bool HandleDownloadButton(int button_id) {
    CEF_REQUIRE_UI_THREAD();
    for (auto& entry : downloads_) {
      if (button_id == entry.pause_button_id) {
        if (entry.callback &&
            !entry.completed && !entry.canceled && !entry.interrupted) {
          if (entry.paused) {
            entry.callback->Resume();
            WriteSmokeTrace(profile_root_,
                            "download-resume-requested-" +
                                std::to_string(entry.id));
          } else {
            entry.callback->Pause();
            WriteSmokeTrace(profile_root_,
                            "download-pause-requested-" +
                                std::to_string(entry.id));
          }
        }
        return true;
      }
      if (button_id == entry.cancel_button_id) {
        if (entry.callback &&
            !entry.completed && !entry.canceled && !entry.interrupted) {
          entry.callback->Cancel();
          WriteSmokeTrace(profile_root_,
                          "download-cancel-requested-" +
                              std::to_string(entry.id));
        }
        return true;
      }
      if (button_id == entry.open_button_id) {
        if (entry.completed) {
          OpenDownloadedFile(entry);
        }
        return true;
      }
    }
    return false;
  }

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

  static std::wstring TrimWhitespace(std::wstring value) {
    const auto first = std::find_if_not(
        value.begin(), value.end(),
        [](wchar_t character) { return std::iswspace(character) != 0; });
    const auto last = std::find_if_not(
        value.rbegin(), value.rend(),
        [](wchar_t character) { return std::iswspace(character) != 0; })
                           .base();
    if (first >= last) {
      return {};
    }
    return std::wstring(first, last);
  }

  static std::wstring Lowercase(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](wchar_t character) {
                     // The Windows C locale does not reliably lowercase
                     // Cyrillic. Normalize Russian uppercase letters directly
                     // so profile search is case-insensitive in Russian UI.
                     if (character >= L'А' && character <= L'Я') {
                       return static_cast<wchar_t>(character + (L'а' - L'А'));
                     }
                     if (character == L'Ё') {
                       return L'ё';
                     }
                     return static_cast<wchar_t>(std::towlower(character));
                   });
    return value;
  }

  static CefString ProfileColorButtonLabel(int color_index) {
    const int safe_index = NormalizeProfileColorIndex(color_index);
    return CefString(std::wstring(L"Цвет: ") +
                     kProfileColorNames[safe_index]);
  }

  void RefreshTabButtonLabel(Tab& tab) {
    if (!tab.tab_button) {
      return;
    }
    std::wstring label = tab.name;
    if (!tab.page_title.empty()) {
      label += L" — " + tab.page_title.substr(0, 36);
    }
    tab.tab_button->SetText(label);
    tab.tab_button->SetBackgroundColor(
        kProfileColors[NormalizeProfileColorIndex(tab.color_index)]);
  }

  void UpdateProfileEditorFromActiveTab() {
    if (active_tab_index_ < 0 ||
        active_tab_index_ >= static_cast<int>(tabs_.size())) {
      if (profile_name_field_) {
        profile_name_field_->SetText(L"");
        profile_name_field_->SetEnabled(false);
      }
      if (profile_description_field_) {
        profile_description_field_->SetText(L"");
        profile_description_field_->SetEnabled(false);
      }
      if (profile_color_button_) {
        profile_color_button_->SetEnabled(false);
      }
      if (profile_save_button_) {
        profile_save_button_->SetEnabled(false);
      }
      return;
    }

    Tab& tab = tabs_[active_tab_index_];
    RefreshTabButtonLabel(tab);
    if (profile_name_field_) {
      profile_name_field_->SetText(tab.name);
      profile_name_field_->SetEnabled(true);
    }
    if (profile_description_field_) {
      profile_description_field_->SetText(tab.description);
      profile_description_field_->SetEnabled(true);
    }
    profile_editor_color_index_ = NormalizeProfileColorIndex(tab.color_index);
    if (profile_color_button_) {
      profile_color_button_->SetText(
          ProfileColorButtonLabel(profile_editor_color_index_));
      profile_color_button_->SetEnabled(true);
    }
    if (profile_save_button_) {
      profile_save_button_->SetText(L"Сохранить");
      profile_save_button_->SetEnabled(true);
    }
  }

  CefRefPtr<CefTextfield> CreateProfileSearchField() {
    auto field = CefTextfield::CreateTextfield(this);
    if (!field) {
      return nullptr;
    }
    field->SetID(kProfileSearchFieldId);
    field->SetFocusable(true);
    field->SetPlaceholderText(
        L"Поиск аккаунта по названию или описанию");
    return field;
  }

  void ClearProfileSearchField() {
    CEF_REQUIRE_UI_THREAD();
    if (!profile_search_panel_ || !profile_search_field_) {
      return;
    }

    // CEF 158 kept the previous contents after SetText(empty) in the smoke
    // scenario even after focus and selection were restored. Recreate this
    // lightweight control instead of relying on the broken clear path.
    profile_search_panel_->RemoveChildView(profile_search_field_);
    profile_search_field_ = CreateProfileSearchField();
    if (!profile_search_field_) {
      WriteSmokeTrace(profile_root_,
                      "profile-manager-search-field-recreate-failed");
      return;
    }

    profile_search_panel_->AddChildViewAt(profile_search_field_, 0);
    const auto search_layout =
        profile_search_panel_->GetLayout()->AsBoxLayout();
    if (search_layout) {
      search_layout->SetFlexForView(profile_search_field_, 1);
    }
    profile_search_panel_->Layout();
    profile_search_field_->RequestFocus();

    const bool cleared = profile_search_field_->GetText().empty();
    WriteSmokeTrace(profile_root_,
                    cleared ? "profile-manager-search-field-recreated-empty"
                            : "profile-manager-search-field-recreate-not-empty");
  }

  int ApplyProfileFilter() {
    CEF_REQUIRE_UI_THREAD();
    const std::wstring query =
        profile_search_field_ ? Lowercase(
                                    TrimWhitespace(profile_search_field_->GetText()
                                                       .ToWString()))
                              : std::wstring();
    int visible_count = 0;
    int first_visible_index = -1;
    for (size_t i = 0; i < tabs_.size(); ++i) {
      auto& tab = tabs_[i];
      const bool matches =
          query.empty() ||
          Lowercase(tab.name).find(query) != std::wstring::npos ||
          Lowercase(tab.description).find(query) != std::wstring::npos;
      tab.filtered_visible = matches;
      if (tab.tab_button) {
        tab.tab_button->SetVisible(matches);
      }
      if (matches) {
        ++visible_count;
        if (first_visible_index < 0) {
          first_visible_index = static_cast<int>(i);
        }
      }
    }

    if (new_profile_button_) {
      new_profile_button_->SetVisible(true);
    }
    tabs_bar_->Layout();

    if (active_tab_index_ >= 0 &&
        active_tab_index_ < static_cast<int>(tabs_.size()) &&
        !tabs_[active_tab_index_].filtered_visible) {
      if (first_visible_index >= 0 &&
          tabs_[first_visible_index].browser_view) {
        ActivateTab(first_visible_index);
      } else {
        for (auto& tab : tabs_) {
          if (tab.browser_view) {
            tab.browser_view->SetVisible(false);
          }
        }
        active_tab_index_ = -1;
        if (address_field_) {
          address_field_->SetText(L"");
        }
        UpdateNavigationButtons();
        UpdateProfileEditorFromActiveTab();
      }
    } else if (active_tab_index_ < 0 && first_visible_index >= 0 &&
               tabs_[first_visible_index].browser_view) {
      ActivateTab(first_visible_index);
    }

    WriteSmokeTrace(profile_root_,
                    "profile-manager-filter-results-" +
                        std::to_string(visible_count));
    return visible_count;
  }

  void CycleProfileEditorColor() {
    CEF_REQUIRE_UI_THREAD();
    if (active_tab_index_ < 0 ||
        active_tab_index_ >= static_cast<int>(tabs_.size())) {
      return;
    }
    profile_editor_color_index_ =
        (profile_editor_color_index_ + 1) % kProfileColorPaletteSize;
    if (profile_color_button_) {
      profile_color_button_->SetText(
          ProfileColorButtonLabel(profile_editor_color_index_));
    }
    tabs_[active_tab_index_].tab_button->SetBackgroundColor(
        kProfileColors[profile_editor_color_index_]);
    if (profile_save_button_) {
      profile_save_button_->SetText(L"Сохранить");
    }
  }

  bool SaveProfileChanges(int profile_id,
                          const std::wstring& requested_name,
                          const std::wstring& requested_description,
                          int requested_color_index) {
    CEF_REQUIRE_UI_THREAD();
    const std::wstring name = TrimWhitespace(requested_name);
    const std::wstring description = TrimWhitespace(requested_description);
    if (name.empty() || name.size() > 64 || description.size() > 512) {
      WriteSmokeTrace(profile_root_,
                      "profile-manager-validation-failed-" +
                          std::to_string(profile_id));
      return false;
    }

    auto metadata = std::find_if(
        profile_metadata_.begin(), profile_metadata_.end(),
        [profile_id](const ProfileMetadata& item) {
          return item.id == profile_id;
        });
    Tab* tab = FindTabById(profile_id);
    if (metadata == profile_metadata_.end() || !tab) {
      return false;
    }

    const ProfileMetadata previous = *metadata;
    metadata->name = name;
    metadata->description = description;
    metadata->color_index = NormalizeProfileColorIndex(requested_color_index);
    tab->name = name;
    tab->description = description;
    tab->color_index = metadata->color_index;
    RefreshTabButtonLabel(*tab);

    if (!SaveProfileMetadata()) {
      *metadata = previous;
      tab->name = previous.name;
      tab->description = previous.description;
      tab->color_index = previous.color_index;
      RefreshTabButtonLabel(*tab);
      WriteSmokeTrace(profile_root_,
                      "profile-manager-persistence-failed-" +
                          std::to_string(profile_id));
      return false;
    }

    WriteSmokeTrace(profile_root_,
                    "profile-manager-saved-" + std::to_string(profile_id));
    return true;
  }

  void SaveActiveProfile() {
    CEF_REQUIRE_UI_THREAD();
    if (active_tab_index_ < 0 ||
        active_tab_index_ >= static_cast<int>(tabs_.size()) ||
        !profile_name_field_ || !profile_description_field_) {
      return;
    }

    const int profile_id = tabs_[active_tab_index_].id;
    const bool saved = SaveProfileChanges(
        profile_id, profile_name_field_->GetText().ToWString(),
        profile_description_field_->GetText().ToWString(),
        profile_editor_color_index_);
    if (saved) {
      UpdateProfileEditorFromActiveTab();
      if (profile_save_button_) {
        profile_save_button_->SetText(L"Сохранено");
      }
      WriteSmokeTrace(profile_root_,
                      "profile-manager-save-confirmed-" +
                          std::to_string(profile_id));
    } else if (profile_save_button_) {
      profile_save_button_->SetText(L"Ошибка ввода");
    }
  }

  void RunProfileManagerSmokeTestIfReady() {
    if (!IsProfileManagerSmokeTestEnabled() ||
        profile_manager_smoke_completed_ || !browser_views_created_ ||
        tabs_.size() != 3 || !profile_search_field_) {
      return;
    }
    profile_manager_smoke_completed_ = true;

    const auto third = std::find_if(
        profile_metadata_.begin(), profile_metadata_.end(),
        [](const ProfileMetadata& item) { return item.id == 3; });
    if (third == profile_metadata_.end()) {
      profile_manager_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-manager-third-profile-missing");
      return;
    }

    const bool recovery_mode =
        IsProfileManagerRecoverySmokeTestEnabled();
    if (recovery_mode) {
      if (!profile_metadata_loaded_from_disk_ ||
          !profile_metadata_recovered_from_backup_for_smoke_ ||
          third->name != L"Аккаунт 3" ||
          !third->description.empty() || third->color_index != 3) {
        profile_manager_smoke_failed_ = true;
        WriteSmokeTrace(profile_root_,
                        "profile-manager-backup-recovery-mismatch");
        return;
      }
      WriteSmokeTrace(profile_root_,
                      "profile-manager-backup-recovery-verified");
    } else if (profile_metadata_loaded_from_disk_) {
      if (third->name != kProfileManagerSmokeName ||
          third->description != kProfileManagerSmokeDescription ||
          third->color_index != kProfileManagerSmokeColorIndex) {
        profile_manager_smoke_failed_ = true;
        WriteSmokeTrace(profile_root_,
                        "profile-manager-persisted-fields-mismatch");
        return;
      }
      WriteSmokeTrace(profile_root_, "profile-manager-restored-3");
    } else {
      if (!SaveProfileChanges(3, kProfileManagerSmokeName,
                              kProfileManagerSmokeDescription,
                              kProfileManagerSmokeColorIndex)) {
        profile_manager_smoke_failed_ = true;
        return;
      }
      WriteSmokeTrace(profile_root_, "profile-manager-fields-written-3");
    }

    profile_search_field_->SetText(
        recovery_mode ? L"АККАУНТ 3" : L"ПОИСК И ОПИСАНИЕ");
    const int matches = ApplyProfileFilter();
    if (matches != 1 || !tabs_[2].filtered_visible ||
        tabs_[0].filtered_visible || tabs_[1].filtered_visible) {
      profile_manager_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-manager-search-failed");
      return;
    }
    WriteSmokeTrace(profile_root_, "profile-manager-search-matched-3");

    ClearProfileSearchField();
    if (!profile_search_field_ ||
        !profile_search_field_->GetText().empty()) {
      profile_manager_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_,
                      "profile-manager-search-clear-text-not-empty");
      return;
    }
    const int restored_count = ApplyProfileFilter();
    if (restored_count != static_cast<int>(tabs_.size())) {
      profile_manager_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-manager-search-clear-failed");
      return;
    }
    WriteSmokeTrace(profile_root_, "profile-manager-search-cleared-3");
  }

  bool IsProfileManagerSmokeTestEnabled() const {
    wchar_t manager_flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_SMOKE_PROFILE_MANAGER", manager_flag,
        static_cast<DWORD>(sizeof(manager_flag) / sizeof(manager_flag[0])));
    return length == 1 && manager_flag[0] == L'1';
  }

  bool IsProfileManagerRecoverySmokeTestEnabled() const {
    wchar_t recovery_flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_SMOKE_PROFILE_MANAGER_RECOVERY", recovery_flag,
        static_cast<DWORD>(sizeof(recovery_flag) / sizeof(recovery_flag[0])));
    return length == 1 && recovery_flag[0] == L'1';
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

  static std::string GetStorageTestMode() {
    char mode[16] = {};
    const DWORD length = GetEnvironmentVariableA(
        "AI_BROWSER_CEF_STORAGE_TEST_MODE", mode,
        static_cast<DWORD>(sizeof(mode)));
    if (length == 0 || length >= sizeof(mode)) {
      return {};
    }
    return std::string(mode, length);
  }

  static std::string GetStorageTestBaseUrl() {
    char url[2048] = {};
    const DWORD length = GetEnvironmentVariableA(
        "AI_BROWSER_CEF_STORAGE_TEST_URL", url,
        static_cast<DWORD>(sizeof(url)));
    if (length == 0 || length >= sizeof(url)) {
      return {};
    }
    return std::string(url, length);
  }

  static std::string GetNavigationTestUrl() {
    char url[256] = {};
    const DWORD length = GetEnvironmentVariableA(
        "AI_BROWSER_CEF_NAVIGATION_TEST_URL", url,
        static_cast<DWORD>(sizeof(url)));
    if (length == 0 || length >= sizeof(url)) {
      return {};
    }
    const std::string requested(url, length);
    // Keep this CI-only probe pinned to a single public, non-authenticated
    // HTTPS origin. Never accept arbitrary URLs from the environment.
    return requested == "https://example.com/" ? requested : std::string();
  }
  static std::string GetPopupTestUrl() {
    char url[256] = {};
    const DWORD length = GetEnvironmentVariableA(
        "AI_BROWSER_CEF_POPUP_TEST_URL", url,
        static_cast<DWORD>(sizeof(url)));
    if (length == 0 || length >= sizeof(url)) {
      return {};
    }
    const std::string requested(url, length);
    // This test must stay on the loopback fixture; never accept an arbitrary URL.
    return requested == "http://127.0.0.1:18766/popup-test.html"
               ? requested
               : std::string();
  }
  static std::string GetDownloadTestUrl() {
    return "http://127.0.0.1:18767/download-payload.bin";
  }
  static std::string GetDownloadControlsTestUrl() {
    return "http://127.0.0.1:18767/download-controls.bin";
  }
  static std::string GetFileUploadTestUrl() {
    return "http://127.0.0.1:18768/file-upload-test.html";
  }
  static std::filesystem::path GetFileDialogTestPath() {
    std::vector<wchar_t> buffer(32768);
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_FILE_DIALOG_TEST_PATH", buffer.data(),
        static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) {
      return {};
    }
    return std::filesystem::path(std::wstring(buffer.data(), length));
  }
  bool IsFileUploadTestEnabled() const {
    wchar_t flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_FILE_UPLOAD_TEST", flag,
        static_cast<DWORD>(sizeof(flag) / sizeof(flag[0])));
    return IsSmokeTestEnabled() && length == 1 && flag[0] == L'1';
  }
  bool IsDownloadTestEnabled() const {
    wchar_t flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_DOWNLOAD_TEST", flag,
        static_cast<DWORD>(sizeof(flag) / sizeof(flag[0])));
    return IsSmokeTestEnabled() && length == 1 && flag[0] == L'1';
  }
  bool IsDownloadControlsTestEnabled() const {
    wchar_t flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_DOWNLOAD_CONTROLS_TEST", flag,
        static_cast<DWORD>(sizeof(flag) / sizeof(flag[0])));
    return IsSmokeTestEnabled() && length == 1 && flag[0] == L'1';
  }
  std::filesystem::path GetDownloadRoot() const {
    if (IsSmokeTestEnabled()) {
      std::vector<wchar_t> buffer(32768);
      const DWORD length = GetEnvironmentVariableW(
          L"AI_BROWSER_CEF_DOWNLOAD_ROOT", buffer.data(),
          static_cast<DWORD>(buffer.size()));
      if (length > 0 && length < buffer.size()) {
        return std::filesystem::path(
            std::wstring(buffer.data(), length));
      }
    }
    // profile_root_ is <app>/data/session-data/cef-profiles/root.
    return std::filesystem::path(profile_root_)
               .parent_path()
               .parent_path()
               .parent_path() /
           L"downloads";
  }
  static std::wstring SanitizeDownloadFileName(
      const CefString& suggested_name) {
    std::wstring name =
        std::filesystem::path(suggested_name.ToWString()).filename().wstring();
    const std::wstring invalid = L"<>:\"/\\|?*";
    for (auto& character : name) {
      if (character < 0x20 || invalid.find(character) != std::wstring::npos) {
        character = L'_';
      }
    }
    while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) {
      name.pop_back();
    }
    if (name.empty() || name == L"." || name == L"..") {
      name = L"download";
    }

    std::wstring stem = std::filesystem::path(name).stem().wstring();
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](wchar_t value) {
                     return static_cast<wchar_t>(std::towupper(value));
                   });
    const bool reserved_name =
        stem == L"CON" || stem == L"PRN" || stem == L"AUX" || stem == L"NUL" ||
        (stem.size() == 4 &&
         (stem.rfind(L"COM", 0) == 0 || stem.rfind(L"LPT", 0) == 0) &&
         stem[3] >= L'1' && stem[3] <= L'9');
    if (reserved_name) {
      name.insert(name.begin(), L'_');
    }
    return name;
  }
  static std::filesystem::path GetUniqueDownloadPath(
      const std::filesystem::path& directory,
      const std::wstring& file_name) {
    const std::filesystem::path requested(file_name);
    std::filesystem::path candidate = directory / requested;
    std::error_code error;
    if (std::filesystem::exists(candidate, error)) {
      for (unsigned int suffix = 1; suffix <= 9999; ++suffix) {
        const std::wstring numbered =
            requested.stem().wstring() + L" (" +
            std::to_wstring(suffix) + L")" +
            requested.extension().wstring();
        candidate = directory / numbered;
        error.clear();
        const bool exists = std::filesystem::exists(candidate, error);
        if (error) {
          throw std::runtime_error(
              "Could not inspect download destination.");
        }
        if (!exists) {
          return candidate;
        }
      }
      throw std::runtime_error(
          "No unused download filename is available.");
    }
    if (error) {
      throw std::runtime_error("Could not inspect download destination.");
    }
    return candidate;
  }
  bool IsStorageTestEnabled() const {
    const std::string mode = GetStorageTestMode();
    return mode == "write" || mode == "verify";
  }

  CefString GetInitialUrlForProfile(int profile_id) const {
    if (IsFileUploadTestEnabled()) {
      UNREFERENCED_PARAMETER(profile_id);
      return CefString(GetFileUploadTestUrl());
    }
    if (IsDownloadTestEnabled()) {
      return CefString(L"about:blank");
    }
    if (IsStorageTestEnabled()) {
      const std::string base_url = GetStorageTestBaseUrl();
      if (base_url.rfind("http://127.0.0.1:", 0) != 0 &&
          base_url.rfind("http://localhost:", 0) != 0) {
        return CefString(L"about:blank");
      }
      const std::string separator =
          base_url.find('?') == std::string::npos ? "?" : "&";
      return CefString(base_url + separator + "mode=" + GetStorageTestMode() +
                       "&profile=" + std::to_string(profile_id));
    }

    const std::string navigation_url = GetNavigationTestUrl();
    if (!navigation_url.empty()) {
      return CefString(navigation_url);
    }

    const std::string popup_url = GetPopupTestUrl();
    if (!popup_url.empty()) {
      return CefString(popup_url + "?profile=" + std::to_string(profile_id));
    }
    return CefString(L"about:blank");
  }
  bool AllProfileStorageTestsSucceeded() const {
    return !tabs_.empty() &&
           std::all_of(tabs_.begin(), tabs_.end(),
                       [](const Tab& tab) {
                         return tab.storage_test_completed &&
                                tab.storage_test_succeeded;
                       });
  }

  static std::string ExpectedCookieValue(int profile_id) {
    return "ai-browser-account-" + std::to_string(profile_id);
  }

  bool IsProfileViewLifecycleSmokeTestEnabled() const {
    wchar_t lifecycle_flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_SMOKE_VIEW_LIFECYCLE", lifecycle_flag,
        static_cast<DWORD>(sizeof(lifecycle_flag) / sizeof(lifecycle_flag[0])));
    return length == 1 && lifecycle_flag[0] == L'1';
  }

  bool IsSmokeTestEnabled() const {
    wchar_t smoke_flag[8] = {};
    const DWORD length = GetEnvironmentVariableW(
        L"AI_BROWSER_CEF_SMOKE_TEST", smoke_flag,
        static_cast<DWORD>(sizeof(smoke_flag) / sizeof(smoke_flag[0])));
    return length == 1 && smoke_flag[0] == L'1';
  }

  bool AllProfilesCookieSet() const {
    return tabs_.size() >= 2 &&
           std::all_of(tabs_.begin(), tabs_.end(),
                       [](const Tab& item) {
                         return item.cookie_set_completed &&
                                item.cookie_operation_succeeded;
                       });
  }

  void StartCookiePersistenceTestIfReady() {
    CEF_REQUIRE_UI_THREAD();
    if (cookie_test_started_ || tabs_.size() < 2 ||
        !std::all_of(tabs_.begin(), tabs_.end(),
                     [](const Tab& item) { return item.cookie_manager_ready; })) {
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

  static int NormalizeProfileColorIndex(int color_index) {
    if (color_index < 0 || color_index >= kProfileColorPaletteSize) {
      return 0;
    }
    return color_index;
  }

  bool ReadProfileMetadataFile(
      const std::filesystem::path& path,
      std::vector<ProfileMetadata>& profiles_out,
      int& next_profile_id_out) const {
    std::error_code size_error;
    const uintmax_t file_size = std::filesystem::file_size(path, size_error);
    if (size_error || file_size == 0 || file_size > 1024 * 1024) {
      return false;
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
      return false;
    }
    const std::string json((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
    if (input.bad() || json.empty()) {
      return false;
    }

    CefRefPtr<CefValue> root_value =
        CefParseJSON(json.data(), json.size(), JSON_PARSER_RFC);
    if (!root_value || root_value->GetType() != VTYPE_DICTIONARY) {
      return false;
    }

    CefRefPtr<CefDictionaryValue> root = root_value->GetDictionary();
    if (!root ||
        root->GetType("schema_version") != VTYPE_INT ||
        root->GetInt("schema_version") != kProfileMetadataSchemaVersion ||
        root->GetType("profiles") != VTYPE_LIST) {
      return false;
    }

    CefRefPtr<CefListValue> list = root->GetList("profiles");
    if (!list || list->GetSize() < 2 ||
        list->GetSize() > kMaximumSavedProfiles) {
      return false;
    }

    std::vector<ProfileMetadata> loaded_profiles;
    int maximum_profile_id = 0;
    for (size_t i = 0; i < list->GetSize(); ++i) {
      CefRefPtr<CefDictionaryValue> entry = list->GetDictionary(i);
      if (!entry ||
          entry->GetType("id") != VTYPE_INT ||
          entry->GetType("name") != VTYPE_STRING) {
        return false;
      }

      ProfileMetadata profile;
      profile.id = entry->GetInt("id");
      profile.name = entry->GetString("name").ToWString();
      if (entry->GetType("description") == VTYPE_STRING) {
        profile.description =
            entry->GetString("description").ToWString();
      }
      if (entry->GetType("color_index") == VTYPE_INT) {
        profile.color_index =
            NormalizeProfileColorIndex(entry->GetInt("color_index"));
      }

      if (profile.id <= 0 || profile.id > 100000 ||
          profile.name.empty() || profile.name.size() > 64 ||
          profile.description.size() > 512) {
        return false;
      }
      for (const auto& existing : loaded_profiles) {
        if (existing.id == profile.id) {
          return false;
        }
      }

      maximum_profile_id = std::max(maximum_profile_id, profile.id);
      loaded_profiles.push_back(std::move(profile));
    }

    int stored_next_id = 0;
    if (root->GetType("next_profile_id") == VTYPE_INT) {
      stored_next_id = root->GetInt("next_profile_id");
    }
    profiles_out = std::move(loaded_profiles);
    next_profile_id_out =
        stored_next_id > maximum_profile_id
            ? stored_next_id
            : maximum_profile_id + 1;
    return true;
  }

  void LoadProfileMetadata() {
    std::error_code directory_error;
    std::filesystem::create_directories(profile_root_, directory_error);

    const std::filesystem::path metadata_path =
        std::filesystem::path(profile_root_) / L"profiles.json";
    const std::filesystem::path backup_path =
        std::filesystem::path(profile_root_) / L"profiles.json.bak";

    std::vector<ProfileMetadata> loaded_profiles;
    int loaded_next_id = 3;
    if (ReadProfileMetadataFile(metadata_path, loaded_profiles,
                                loaded_next_id)) {
      profile_metadata_ = std::move(loaded_profiles);
      next_profile_id_ = loaded_next_id;
      profile_metadata_loaded_from_disk_ = true;
      return;
    }

    if (ReadProfileMetadataFile(backup_path, loaded_profiles,
                                loaded_next_id)) {
      profile_metadata_ = std::move(loaded_profiles);
      next_profile_id_ = loaded_next_id;
      profile_metadata_loaded_from_disk_ = true;
      profile_metadata_recovered_from_backup_ = true;
      profile_metadata_recovered_from_backup_for_smoke_ = true;
      WriteSmokeTrace(profile_root_, "profile-metadata-recovered-from-backup");
      return;
    }

    const bool main_exists =
        GetFileAttributesW(metadata_path.c_str()) != INVALID_FILE_ATTRIBUTES;
    const bool backup_exists =
        GetFileAttributesW(backup_path.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (main_exists) {
      const std::filesystem::path corrupt_path =
          std::filesystem::path(profile_root_) / L"profiles.json.corrupt";
      MoveFileExW(metadata_path.c_str(), corrupt_path.c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
    if (backup_exists) {
      const std::filesystem::path corrupt_backup_path =
          std::filesystem::path(profile_root_) / L"profiles.json.corrupt.bak";
      MoveFileExW(backup_path.c_str(), corrupt_backup_path.c_str(),
                  MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }

    profile_metadata_.clear();
    profile_metadata_.push_back(
        ProfileMetadata{1, L"Аккаунт 1", L"", 0});
    profile_metadata_.push_back(
        ProfileMetadata{2, L"Аккаунт 2", L"", 1});
    next_profile_id_ = 3;
    profile_metadata_loaded_from_disk_ = false;
  }

  bool WriteProfileMetadataAtomically(const std::filesystem::path& path,
                                      const std::string& data) {
    const std::filesystem::path temporary_path =
        std::filesystem::path(path.wstring() + L".tmp");
    const std::filesystem::path backup_path =
        std::filesystem::path(path.wstring() + L".bak");

    HANDLE file = CreateFileW(temporary_path.c_str(), GENERIC_WRITE, 0,
                              nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      WriteSmokeTrace(profile_root_,
                      "profile-metadata-temp-create-failed-" +
                          std::to_string(GetLastError()));
      return false;
    }

    DWORD bytes_written = 0;
    const DWORD bytes_to_write = static_cast<DWORD>(data.size());
    const bool wrote_all =
        WriteFile(file, data.data(), bytes_to_write, &bytes_written, nullptr) &&
        bytes_written == bytes_to_write;
    const bool flushed = wrote_all && FlushFileBuffers(file);
    const DWORD write_error = flushed ? ERROR_SUCCESS : GetLastError();
    CloseHandle(file);
    if (!flushed) {
      DeleteFileW(temporary_path.c_str());
      WriteSmokeTrace(profile_root_,
                      "profile-metadata-temp-flush-failed-" +
                          std::to_string(write_error));
      return false;
    }

    const bool destination_exists =
        GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
    BOOL committed = FALSE;

    if (destination_exists && profile_metadata_recovered_from_backup_) {
      // Preserve the known-good backup while replacing a damaged main file.
      committed = MoveFileExW(
          temporary_path.c_str(), path.c_str(),
          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    } else if (destination_exists) {
      // Copy the current valid file to the backup first. If backup creation or
      // flushing fails, the current metadata file remains untouched.
      if (!CopyFileW(path.c_str(), backup_path.c_str(), FALSE)) {
        const DWORD backup_error = GetLastError();
        DeleteFileW(temporary_path.c_str());
        WriteSmokeTrace(profile_root_,
                        "profile-metadata-backup-copy-failed-" +
                            std::to_string(backup_error));
        return false;
      }

      HANDLE backup_file = CreateFileW(
          backup_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
      if (backup_file == INVALID_HANDLE_VALUE) {
        const DWORD backup_error = GetLastError();
        DeleteFileW(temporary_path.c_str());
        WriteSmokeTrace(profile_root_,
                        "profile-metadata-backup-open-failed-" +
                            std::to_string(backup_error));
        return false;
      }

      const bool backup_flushed = FlushFileBuffers(backup_file) != FALSE;
      const DWORD backup_flush_error =
          backup_flushed ? ERROR_SUCCESS : GetLastError();
      CloseHandle(backup_file);
      if (!backup_flushed) {
        DeleteFileW(temporary_path.c_str());
        WriteSmokeTrace(profile_root_,
                        "profile-metadata-backup-flush-failed-" +
                            std::to_string(backup_flush_error));
        return false;
      }

      // temporary_path and path share the same directory/volume. The
      // replacement and write-through behavior are supported by MoveFileExW.
      committed = MoveFileExW(
          temporary_path.c_str(), path.c_str(),
          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    } else {
      committed = MoveFileExW(temporary_path.c_str(), path.c_str(),
                              MOVEFILE_WRITE_THROUGH);
    }

    if (!committed) {
      const DWORD commit_error = GetLastError();
      DeleteFileW(temporary_path.c_str());
      WriteSmokeTrace(profile_root_,
                      "profile-metadata-commit-failed-" +
                          std::to_string(commit_error));
      return false;
    }
    profile_metadata_recovered_from_backup_ = false;
    WriteSmokeTrace(profile_root_, "profile-metadata-commit-complete");
    return true;
  }

  bool SaveProfileMetadata() {
    if (profile_metadata_.size() < 2 ||
        profile_metadata_.size() > kMaximumSavedProfiles) {
      return false;
    }

    CefRefPtr<CefDictionaryValue> root = CefDictionaryValue::Create();
    CefRefPtr<CefListValue> list = CefListValue::Create();
    if (!root || !list || !list->SetSize(profile_metadata_.size())) {
      return false;
    }

    root->SetInt("schema_version", kProfileMetadataSchemaVersion);
    root->SetInt("next_profile_id", next_profile_id_);
    for (size_t i = 0; i < profile_metadata_.size(); ++i) {
      const auto& profile = profile_metadata_[i];
      CefRefPtr<CefDictionaryValue> entry = CefDictionaryValue::Create();
      if (!entry) {
        return false;
      }
      entry->SetInt("id", profile.id);
      entry->SetString("name", CefString(profile.name));
      entry->SetString("description", CefString(profile.description));
      entry->SetInt("color_index",
                    NormalizeProfileColorIndex(profile.color_index));
      if (!list->SetDictionary(i, entry)) {
        return false;
      }
    }
    if (!root->SetList("profiles", list)) {
      return false;
    }

    CefRefPtr<CefValue> root_value = CefValue::Create();
    if (!root_value || !root_value->SetDictionary(root)) {
      return false;
    }
    const CefString serialized =
        CefWriteJSON(root_value, JSON_WRITER_PRETTY_PRINT);
    const std::string json = serialized.ToString();
    if (json.empty() || json.size() > 1024 * 1024) {
      return false;
    }

    CefRefPtr<CefValue> verification =
        CefParseJSON(json.data(), json.size(), JSON_PARSER_RFC);
    if (!verification || verification->GetType() != VTYPE_DICTIONARY) {
      return false;
    }

    std::error_code directory_error;
    std::filesystem::create_directories(profile_root_, directory_error);
    if (directory_error) {
      return false;
    }
    const std::filesystem::path metadata_path =
        std::filesystem::path(profile_root_) / L"profiles.json";
    return WriteProfileMetadataAtomically(metadata_path, json);
  }

  void CreateProfileTab(const ProfileMetadata& profile) {
    CEF_REQUIRE_UI_THREAD();

    const std::filesystem::path profile_path =
        std::filesystem::path(profile_root_) /
        (L"account-" + std::to_wstring(profile.id));
    std::error_code error;
    std::filesystem::create_directories(profile_path, error);
    if (error) {
      WriteSmokeTrace(profile_root_,
                      "profile-directory-create-failed-" +
                          std::to_string(profile.id));
      return;
    }

    Tab tab;
    tab.id = profile.id;
    tab.name = profile.name;
    tab.description = profile.description;
    tab.color_index = NormalizeProfileColorIndex(profile.color_index);
    tab.tab_button = CreateButton(profile.name,
                                  kProfileButtonIdBase + profile.id);
    tab.tab_button->SetBackgroundColor(kProfileColors[tab.color_index]);
    tabs_.push_back(std::move(tab));

    // Register the profile before creating its context so even an immediate
    // initialization callback can find its owning tab.
    Tab& stored_tab = tabs_.back();
    stored_tab.request_context_handler =
        new ProfileRequestContextHandler(this, profile.id);

    CefRequestContextSettings context_settings;
    CefString(&context_settings.cache_path) = profile_path.wstring();
    context_settings.persist_session_cookies = true;

    stored_tab.request_context = CefRequestContext::CreateContext(
        context_settings, stored_tab.request_context_handler);
    if (!stored_tab.request_context) {
      WriteSmokeTrace(profile_root_,
                      "profile-request-context-create-failed-" +
                          std::to_string(profile.id));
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
    if (!tabs_bar_ || profile_metadata_.size() >= kMaximumSavedProfiles) {
      return;
    }

    const int profile_id = next_profile_id_;
    ProfileMetadata metadata;
    metadata.id = profile_id;
    metadata.name = L"Аккаунт " + std::to_wstring(profile_id);
    metadata.description.clear();
    metadata.color_index = profile_id % kProfileColorPaletteSize;

    const size_t previous_size = tabs_.size();
    CreateProfileTab(metadata);
    if (tabs_.size() != previous_size + 1) {
      WriteSmokeTrace(profile_root_,
                      "profile-tab-add-failed-" +
                          std::to_string(profile_id));
      return;
    }

    profile_metadata_.push_back(metadata);
    next_profile_id_ = profile_id + 1;
    if (!SaveProfileMetadata()) {
      profile_metadata_save_failed_ = true;
      WriteSmokeTrace(profile_root_,
                      "profile-metadata-save-failed-" +
                          std::to_string(profile_id));
    } else {
      WriteSmokeTrace(profile_root_,
                      "profile-metadata-saved-" +
                          std::to_string(profile_id));
    }

    Tab& tab = tabs_.back();
    tab.activate_when_ready = true;
    tabs_bar_->AddChildView(tab.tab_button);
    browser_views_created_ = false;
    ApplyProfileFilter();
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
      if (IsDynamicTabsSmokeTestEnabled() && !dynamic_smoke_profile_added_ &&
          tabs_.size() == 2) {
        // Create the third profile before the initial cookie probe so its
        // session cookie is also written, flushed, and later verified after
        // restart rather than merely checking its RequestContext identity.
        dynamic_smoke_profile_added_ = true;
        AddProfileTab();
        return;
      }
      if (!cookie_managers_requested_) {
        // Wait until every saved profile has an initialized RequestContext.
        // This includes all three profiles in the dynamic CI persistence test.
        if (tabs_.size() < 2 || !AreAllProfileContextsReady()) {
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
    if (IsStorageTestEnabled() && GetStorageTestBaseUrl().empty()) {
      profile_storage_test_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-storage-test-url-missing");
    }
    int activation_index = -1;
    bool created_any_browser_view = false;

    for (size_t i = 0; i < tabs_.size(); ++i) {
      auto& tab = tabs_[i];
      if (!tab.request_context_ready || tab.browser_view) {
        continue;
      }

      const CefString initial_url = GetInitialUrlForProfile(tab.id);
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
        if (tab.filtered_visible) {
          activation_index = static_cast<int>(i);
        }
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
               !tabs_[active_tab_index_].browser_view ||
               !tabs_[active_tab_index_].filtered_visible) {
      int first_visible_ready_tab = -1;
      for (size_t i = 0; i < tabs_.size(); ++i) {
        if (tabs_[i].filtered_visible && tabs_[i].browser_view) {
          first_visible_ready_tab = static_cast<int>(i);
          break;
        }
      }
      if (first_visible_ready_tab >= 0) {
        ActivateTab(first_visible_ready_tab);
      }
    } else if (created_any_browser_view) {
      ActivateTab(active_tab_index_);
    }

    if (IsSmokeTestEnabled() && IsDynamicTabsSmokeTestEnabled() &&
        !dynamic_smoke_profile_added_ && initial_pair_views_created_ &&
        tabs_.size() == 2) {
      dynamic_smoke_profile_added_ = true;
      AddProfileTab();
    }

    RunProfileManagerSmokeTestIfReady();
    RunProfileViewLifecycleSmokeTestIfReady();
    WriteSmokeReadyMarker();
  }


  void RunProfileViewLifecycleSmokeTestIfReady() {
    CEF_REQUIRE_UI_THREAD();
    if (!IsProfileViewLifecycleSmokeTestEnabled() ||
        profile_view_lifecycle_smoke_started_ ||
        profile_view_lifecycle_smoke_failed_ || !browser_views_created_ ||
        tabs_.size() < 2 || created_browser_count_ < tabs_.size()) {
      return;
    }
    if (IsProfileManagerSmokeTestEnabled() &&
        !profile_manager_smoke_completed_) {
      return;
    }

    Tab& tab = tabs_.front();
    const auto browser = tab.browser_view ? tab.browser_view->GetBrowser() : nullptr;
    if (!browser || !browser->GetHost() || !tab.request_context ||
        !tab.cookie_manager) {
      // BrowserViews can be attached before CEF finishes creating their
      // Browser objects. OnAfterCreated re-enters this smoke test once all
      // initial profile browsers are available.
      return;
    }

    profile_view_lifecycle_smoke_started_ = true;
    profile_view_lifecycle_profile_id_ = tab.id;
    profile_view_lifecycle_original_context_ = tab.request_context;
    WriteSmokeTrace(profile_root_,
                    "profile-view-close-requested-" + std::to_string(tab.id));
    browser->GetHost()->CloseBrowser(false);
  }

  void VerifyReopenedProfileViewIfNeeded(CefRefPtr<CefBrowser> browser) {
    CEF_REQUIRE_UI_THREAD();
    if (!IsProfileViewLifecycleSmokeTestEnabled() ||
        !profile_view_lifecycle_reopen_requested_ ||
        profile_view_lifecycle_reopen_context_verified_ || !browser) {
      return;
    }

    const int index = FindTab(browser);
    if (index < 0 ||
        tabs_[index].id != profile_view_lifecycle_profile_id_) {
      return;
    }

    const auto host = browser->GetHost();
    const auto actual_context = host ? host->GetRequestContext() : nullptr;
    if (!actual_context || !tabs_[index].request_context ||
        !profile_view_lifecycle_original_context_ ||
        !actual_context->IsSame(tabs_[index].request_context) ||
        !actual_context->IsSame(profile_view_lifecycle_original_context_)) {
      profile_view_lifecycle_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-view-reopen-context-identity-failed");
      return;
    }

    profile_view_lifecycle_reopen_context_verified_ = true;
    WriteSmokeTrace(profile_root_,
                    "profile-view-reopen-context-verified-" +
                        std::to_string(profile_view_lifecycle_profile_id_));
    const bool accepted = tabs_[index].cookie_manager->VisitUrlCookies(
        L"https://example.com/", true,
        new ProfileCookieVisitor(this, tabs_[index].id,
                                 "ai_browser_session_probe",
                                 ExpectedCookieValue(tabs_[index].id)));
    if (!accepted) {
      profile_view_lifecycle_smoke_failed_ = true;
      WriteSmokeTrace(profile_root_, "profile-view-reopen-cookie-visit-rejected");
      return;
    }
    profile_view_lifecycle_cookie_visit_pending_ = true;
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
        !cookie_flow_complete_ || cookie_test_failed_ ||
        (IsProfileViewLifecycleSmokeTestEnabled() &&
         (!profile_view_lifecycle_smoke_completed_ ||
          profile_view_lifecycle_smoke_failed_)) ||
        profile_metadata_save_failed_ ||
        (IsProfileManagerSmokeTestEnabled() &&
         (!profile_manager_smoke_completed_ || profile_manager_smoke_failed_)) ||
        (IsStorageTestEnabled() &&
         (profile_storage_test_failed_ ||
          !AllProfileStorageTestsSucceeded())) ||
        (IsDownloadTestEnabled() &&
         (!download_test_completed_ || download_test_failed_)) ||
        (IsDownloadControlsTestEnabled() &&
         (!download_controls_test_completed_ ||
          download_controls_test_failed_)) ||
        (IsFileUploadTestEnabled() &&
         (!file_dialog_test_selected_ || !file_upload_test_completed_ ||
          file_upload_test_failed_))) {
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

  void StartPopupSequenceIfReady() {
    CEF_REQUIRE_UI_THREAD();
    if (popup_sequence_started_ || GetPopupTestUrl().empty() ||
        popup_test_failed_ || tabs_.size() < 3) {
      return;
    }
    const bool all_parents_loaded = std::all_of(
        tabs_.begin(), tabs_.end(),
        [](const Tab& tab) { return tab.popup_parent_loaded; });
    if (!all_parents_loaded) {
      return;
    }

    popup_sequence_started_ = true;
    popup_sequence_index_ = 0;
    WriteSmokeTrace(profile_root_, "profile-popup-sequence-started");
    TriggerPopupForCurrentProfile();
  }

  void TriggerPopupForCurrentProfile() {
    CEF_REQUIRE_UI_THREAD();
    if (!popup_sequence_started_ || popup_test_failed_) {
      return;
    }
    if (popup_sequence_index_ >= tabs_.size()) {
      popup_waiting_profile_id_ = 0;
      popup_sequence_completed_ = true;
      WriteSmokeTrace(profile_root_, "profile-popup-sequence-completed");
      return;
    }

    Tab& tab = tabs_[popup_sequence_index_];
    if (!tab.browser_view || !tab.filtered_visible ||
        !tab.browser_view->GetBrowser()) {
      popup_test_failed_ = true;
      WriteSmokeTrace(profile_root_,
                      "profile-popup-browser-view-unavailable-" +
                          std::to_string(tab.id));
      return;
    }

    ActivateTab(static_cast<int>(popup_sequence_index_));
    const auto browser = tab.browser_view->GetBrowser();
    const auto host = browser ? browser->GetHost() : nullptr;
    if (!host) {
      popup_test_failed_ = true;
      WriteSmokeTrace(profile_root_,
                      "profile-popup-browser-host-unavailable-" +
                          std::to_string(tab.id));
      return;
    }

    popup_waiting_profile_id_ = tab.id;
    WriteSmokeTrace(
        profile_root_,
        "profile-popup-tab-activated-" + std::to_string(tab.id));
    if (!CefPostDelayedTask(
            TID_UI, new PopupClickTask(browser, profile_root_, tab.id), 250)) {
      popup_test_failed_ = true;
      WriteSmokeTrace(
          profile_root_,
          "profile-popup-click-task-post-failed-" +
              std::to_string(tab.id));
    }
  }

  void CompletePopupSequenceForProfile(int profile_id) {
    CEF_REQUIRE_UI_THREAD();
    if (!popup_sequence_started_ ||
        popup_waiting_profile_id_ != profile_id) {
      popup_test_failed_ = true;
      WriteSmokeTrace(profile_root_,
                      "profile-popup-sequence-order-mismatch-" +
                          std::to_string(profile_id));
      return;
    }

    popup_waiting_profile_id_ = 0;
    ++popup_sequence_index_;
    TriggerPopupForCurrentProfile();
  }
  int FindPopupProfileId(CefRefPtr<CefBrowser> browser) const {
    if (!browser) {
      return 0;
    }
    const int browser_id = browser->GetIdentifier();
    const auto it = std::find_if(
        popup_browser_profiles_.begin(), popup_browser_profiles_.end(),
        [browser_id](const std::pair<int, int>& item) {
          return item.first == browser_id;
        });
    return it == popup_browser_profiles_.end() ? 0 : it->second;
  }
  void ActivateTab(int index) {
    CEF_REQUIRE_UI_THREAD();
    if (index < 0 || index >= static_cast<int>(tabs_.size())) {
      return;
    }

    if (!tabs_[index].filtered_visible) {
      return;
    }
    if (!tabs_[index].browser_view) {
      tabs_[index].activate_when_ready = true;
      CreateBrowserViewsWhenContextsReady();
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
    UpdateProfileEditorFromActiveTab();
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

  void CloseActiveProfileView() {
    CEF_REQUIRE_UI_THREAD();
    const auto browser = ActiveBrowser();
    if (!browser || !browser->GetHost() || active_tab_index_ < 0 ||
        active_tab_index_ >= static_cast<int>(tabs_.size())) {
      return;
    }
    WriteSmokeTrace(profile_root_,
                    "profile-view-user-close-requested-" +
                        std::to_string(tabs_[active_tab_index_].id));
    browser->GetHost()->CloseBrowser(false);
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
    if (close_page_button_) {
      close_page_button_->SetEnabled(browser != nullptr);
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
  bool profile_metadata_loaded_from_disk_ = false;
  bool profile_metadata_recovered_from_backup_ = false;
  bool profile_metadata_recovered_from_backup_for_smoke_ = false;
  bool profile_metadata_save_failed_ = false;
  bool profile_manager_smoke_completed_ = false;
  bool profile_manager_smoke_failed_ = false;
  bool profile_storage_test_failed_ = false;
  bool download_test_started_ = false;
  bool download_test_completed_ = false;
  bool download_test_failed_ = false;
  bool download_controls_test_started_ = false;
  bool download_controls_test_completed_ = false;
  bool download_controls_test_failed_ = false;
  uint32_t download_controls_primary_id_ = 0;
  int download_controls_test_phase_ = 0;
  int64_t download_controls_paused_bytes_ = 0;
  bool file_upload_test_started_ = false;
  bool file_dialog_test_selected_ = false;
  bool file_upload_test_completed_ = false;
  bool file_upload_test_failed_ = false;
  bool popup_test_failed_ = false;
  bool popup_sequence_started_ = false;
  bool popup_sequence_completed_ = false;
  bool profile_view_lifecycle_smoke_started_ = false;
  bool profile_view_lifecycle_close_completed_ = false;
  bool profile_view_lifecycle_reopen_requested_ = false;
  bool profile_view_lifecycle_reopen_context_verified_ = false;
  bool profile_view_lifecycle_cookie_visit_pending_ = false;
  bool profile_view_lifecycle_smoke_completed_ = false;
  bool profile_view_lifecycle_smoke_failed_ = false;
  int profile_view_lifecycle_profile_id_ = 0;
  CefRefPtr<CefRequestContext> profile_view_lifecycle_original_context_;
  size_t popup_sequence_index_ = 0;
  int popup_waiting_profile_id_ = 0;
  std::vector<std::pair<int, int>> popup_browser_profiles_;
  std::vector<std::pair<int, int>> closing_browser_profiles_;
  int profile_editor_color_index_ = 0;
  int next_profile_id_ = 3;
  int next_download_control_id_ = kDownloadActionButtonIdBase;
  int next_download_info_field_id_ = kDownloadInfoFieldIdBase;
  std::vector<ProfileMetadata> profile_metadata_;
  std::vector<DownloadEntry> downloads_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<CefPanel> root_panel_;
  CefRefPtr<CefPanel> tabs_bar_;
  CefRefPtr<CefPanel> profile_search_panel_;
  CefRefPtr<CefPanel> profile_editor_panel_;
  CefRefPtr<CefPanel> navigation_bar_;
  CefRefPtr<CefPanel> content_panel_;
  CefRefPtr<CefPanel> downloads_panel_;
  CefRefPtr<CefPanel> downloads_header_panel_;
  CefRefPtr<CefScrollView> downloads_scroll_view_;
  CefRefPtr<CefPanel> downloads_list_panel_;
  CefRefPtr<CefTextfield> downloads_title_field_;
  CefRefPtr<CefTextfield> downloads_empty_field_;
  CefRefPtr<CefLabelButton> downloads_folder_button_;
  CefRefPtr<CefLabelButton> downloads_close_button_;
  CefRefPtr<CefLabelButton> download_manager_button_;
  CefRefPtr<CefLabelButton> close_page_button_;
  CefRefPtr<CefLabelButton> back_button_;
  CefRefPtr<CefLabelButton> forward_button_;
  CefRefPtr<CefLabelButton> reload_button_;
  CefRefPtr<CefLabelButton> go_button_;
  CefRefPtr<CefTextfield> address_field_;
  CefRefPtr<CefTextfield> profile_search_field_;
  CefRefPtr<CefTextfield> profile_name_field_;
  CefRefPtr<CefTextfield> profile_description_field_;
  CefRefPtr<CefLabelButton> profile_find_button_;
  CefRefPtr<CefLabelButton> profile_clear_search_button_;
  CefRefPtr<CefLabelButton> profile_color_button_;
  CefRefPtr<CefLabelButton> profile_save_button_;
  CefRefPtr<CefLabelButton> new_profile_button_;
  std::vector<Tab> tabs_;

  IMPLEMENT_REFCOUNTING(BrowserWindow);
};

void ProfileViewLifecycleReopenTask::Execute() {
  CEF_REQUIRE_UI_THREAD();
  owner_->ReopenProfileViewForLifecycleSmoke(profile_id_);
}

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
