import { useEffect, useMemo, useRef, useState } from "react";
import type { FormEvent, KeyboardEvent } from "react";
import type {
  BrowserSnapshot,
  BrowserTab,
  FindInPageOptions,
  FindInPageResult,
  SessionDetails
} from "../shared/types";
import { formatZoomPercent, nextZoomFactor } from "../shared/browser-controls";
import { MAX_TABS, SESSION_COLORS } from "../shared/types";

const EMPTY_STATE: BrowserSnapshot = {
  tabs: [],
  sessions: [],
  activeTabId: "",
  permissionRequests: [],
  downloads: []
};

function formatBytes(value: number): string {
  if (!Number.isFinite(value) || value <= 0) {
    return "0 Б";
  }
  const units = ["Б", "КБ", "МБ", "ГБ", "ТБ"];
  let size = value;
  let unitIndex = 0;
  while (size >= 1024 && unitIndex < units.length - 1) {
    size /= 1024;
    unitIndex += 1;
  }
  const precision = unitIndex === 0 || size >= 100 ? 0 : size >= 10 ? 1 : 2;
  return size.toFixed(precision) + " " + units[unitIndex];
}

function getDownloadStatusLabel(state: string): string {
  switch (state) {
    case "completed": return "Завершено";
    case "cancelled": return "Отменено";
    case "interrupted": return "Прервано";
    case "paused": return "Пауза";
    default: return "Загружается";
  }
}

function App() {
  const [snapshot, setSnapshot] = useState<BrowserSnapshot>(EMPTY_STATE);
  const [address, setAddress] = useState("");
  const [tabSearch, setTabSearch] = useState("");
  const [sessionEditorOpen, setSessionEditorOpen] = useState(false);
  const [sessionListOpen, setSessionListOpen] = useState(false);
  const [downloadsOpen, setDownloadsOpen] = useState(false);
  const [findOpen, setFindOpen] = useState(false);
  const [findQuery, setFindQuery] = useState("");
  const [findMatchCase, setFindMatchCase] = useState(false);
  const [findResult, setFindResult] = useState<FindInPageResult | null>(null);
  const [sessionDraft, setSessionDraft] = useState<SessionDetails>({
    sessionName: "",
    sessionDescription: "",
    sessionColor: SESSION_COLORS[0]
  });
  const [operationError, setOperationError] = useState("");
  const addressRef = useRef<HTMLInputElement>(null);
  const findInputRef = useRef<HTMLInputElement>(null);

  const activeTab = snapshot.tabs.find((tab) => tab.id === snapshot.activeTabId);
  const visibleSessions = useMemo(() => {
    const query = tabSearch.trim().toLocaleLowerCase();
    if (!query) {
      return snapshot.sessions;
    }
    return snapshot.sessions.filter((account) =>
      [account.name, account.description].join(" ").toLocaleLowerCase().includes(query)
    );
  }, [snapshot.sessions, tabSearch]);

  const visibleTabs = useMemo(() => {
    const query = tabSearch.trim().toLocaleLowerCase();
    if (!query) {
      return snapshot.tabs;
    }

    return snapshot.tabs.filter((tab) => {
      const searchable = [
        tab.title,
        tab.url,
        tab.sessionName,
        tab.sessionDescription
      ].join(" ").toLocaleLowerCase();

      return searchable.includes(query);
    });
  }, [snapshot.tabs, tabSearch]);

  useEffect(() => {
    let mounted = true;

    void window.browser.getState()
      .then((state) => {
        if (mounted) {
          setSnapshot(state);
        }
      })
      .catch((error: unknown) => {
        setOperationError(error instanceof Error ? error.message : String(error));
      });

    const unsubscribe = window.browser.onStateChanged((state) => {
      if (mounted) {
        setSnapshot(state);
      }
    });

    return () => {
      mounted = false;
      unsubscribe();
    };
  }, []);

  useEffect(() => {
    setAddress(activeTab?.url || "");
    document.title = activeTab
      ? (activeTab.title + " — AI Browser")
      : "AI Browser";
  }, [activeTab?.id, activeTab?.url, activeTab?.title]);

  useEffect(() => {
    const unsubscribeResult = window.browser.onFindInPageResult((result) => {
      if (result.tabId === activeTab?.id) {
        setFindResult(result);
      }
    });
    const unsubscribeRequest = window.browser.onFindRequested((tabId) => {
      if (tabId !== activeTab?.id) {
        return;
      }
      setFindResult(null);
      setFindOpen(true);
      setDownloadsOpen(false);
      setSessionListOpen(false);
    });

    return () => {
      unsubscribeResult();
      unsubscribeRequest();
    };
  }, [activeTab?.id]);

  useEffect(() => {
    if (findOpen) {
      findInputRef.current?.focus();
      findInputRef.current?.select();
    }
  }, [findOpen]);

  useEffect(() => {
    setFindResult(null);
    if (findOpen && activeTab && findQuery.trim()) {
      void window.browser.findInPage(activeTab.id, findQuery, {
        forward: true,
        findNext: true,
        matchCase: findMatchCase
      });
    }
  }, [activeTab?.id]);

  useEffect(() => {
    function handleShortcuts(event: globalThis.KeyboardEvent) {
      const target = event.target as HTMLElement | null;
      const isTyping = target instanceof HTMLInputElement ||
        target instanceof HTMLTextAreaElement ||
        Boolean(target?.isContentEditable);

      if (event.ctrlKey && event.key.toLowerCase() === "f") {
        event.preventDefault();
        openFindBar();
        return;
      }

      if (event.ctrlKey && event.key === "0" && activeTab) {
        event.preventDefault();
        void runOperation(() => window.browser.setZoomFactor(activeTab.id, 1));
        return;
      }

      if (event.ctrlKey && (event.key === "+" || (event.key === "=" && event.shiftKey)) && activeTab) {
        event.preventDefault();
        void runOperation(() => window.browser.setZoomFactor(
          activeTab.id,
          nextZoomFactor(activeTab.zoomFactor, 1)
        ));
        return;
      }

      if (event.ctrlKey && (event.key === "-" || event.key === "_") && activeTab) {
        event.preventDefault();
        void runOperation(() => window.browser.setZoomFactor(
          activeTab.id,
          nextZoomFactor(activeTab.zoomFactor, -1)
        ));
        return;
      }

      if (event.ctrlKey && event.key.toLowerCase() === "l") {
        event.preventDefault();
        addressRef.current?.focus();
        addressRef.current?.select();
        return;
      }

      if (event.ctrlKey && event.key.toLowerCase() === "t") {
        event.preventDefault();
        void runOperation(() => window.browser.createTab());
        return;
      }

      if (event.ctrlKey && event.key.toLowerCase() === "w") {
        event.preventDefault();
        if (activeTab) {
          void runOperation(() => window.browser.closeTab(activeTab.id));
        }
        return;
      }

      if (!isTyping && event.altKey && event.key === "ArrowLeft" && activeTab) {
        event.preventDefault();
        void runOperation(() => window.browser.goBack(activeTab.id));
      }

      if (!isTyping && event.altKey && event.key === "ArrowRight" && activeTab) {
        event.preventDefault();
        void runOperation(() => window.browser.goForward(activeTab.id));
      }

      if (event.ctrlKey && event.key.toLowerCase() === "r" && activeTab) {
        event.preventDefault();
        void runOperation(() => window.browser.reload(activeTab.id));
      }
    }

    window.addEventListener("keydown", handleShortcuts);
    return () => window.removeEventListener("keydown", handleShortcuts);
  }, [activeTab]);

  async function runOperation(operation: () => Promise<void>) {
    setOperationError("");
    try {
      await operation();
    } catch (error) {
      setOperationError(error instanceof Error ? error.message : String(error));
    }
  }

  function openFindBar() {
    setSessionListOpen(false);
    setDownloadsOpen(false);
    setFindResult(null);
    setFindOpen(true);
  }

  function closeFindBar() {
    setFindOpen(false);
    setFindQuery("");
    setFindResult(null);
    if (activeTab) {
      void runOperation(() => window.browser.stopFindInPage(activeTab.id));
    }
  }

  function searchPage(query: string, options: FindInPageOptions) {
    setFindResult(null);
    if (activeTab) {
      void runOperation(() => window.browser.findInPage(activeTab.id, query, options));
    }
  }

  function moveFind(forward: boolean) {
    if (!activeTab || !findQuery.trim()) {
      return;
    }
    searchPage(findQuery, {
      forward,
      findNext: false,
      matchCase: findMatchCase
    });
  }

  function handleFindKeyDown(event: KeyboardEvent<HTMLInputElement>) {
    if (event.key === "Enter") {
      event.preventDefault();
      moveFind(!event.shiftKey);
    } else if (event.key === "Escape") {
      event.preventDefault();
      closeFindBar();
    }
  }

  function submitAddress(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!activeTab) {
      return;
    }

    void runOperation(() => window.browser.navigate(activeTab.id, address));
  }

  function editSession(tab: BrowserTab) {
    setSessionDraft({
      sessionName: tab.sessionName,
      sessionDescription: tab.sessionDescription,
      sessionColor: tab.sessionColor
    });
    setSessionEditorOpen(true);
  }

  function submitSession(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();
    if (!activeTab) {
      return;
    }

    void runOperation(async () => {
      await window.browser.updateSession(activeTab.id, sessionDraft);
      setSessionEditorOpen(false);
    });
  }

  function handleAddressKeyDown(event: KeyboardEvent<HTMLInputElement>) {
    if (event.key === "Escape") {
      setAddress(activeTab?.url || "");
      addressRef.current?.blur();
    }
  }

  return (
    <div className="app-shell">
      <header className="browser-header">
        <div className="tab-strip">
          <div className="brand">
            <span className="brand-mark">AI</span>
            <span className="brand-name">AI Browser</span>
          </div>

          {sessionListOpen ? (
            <div className="session-quick-list" aria-label="Сохранённые аккаунты">
              {visibleSessions.map((account) => (
                <button
                  className={"session-chip" + (account.id === activeTab?.sessionId ? " active" : "")}
                  type="button"
                  key={account.id}
                  title={account.description || account.name}
                  onClick={() => {
                    setSessionListOpen(false);
                    void runOperation(() => window.browser.openSessionTab(account.id));
                  }}
                >
                  <span className="session-chip-dot" style={{ backgroundColor: account.color }} />
                  <span className="session-chip-label">{account.name}</span>
                </button>
              ))}
              {visibleSessions.length === 0 ? (
                <span className="session-quick-empty">Аккаунты не найдены</span>
              ) : null}
            </div>
          ) : (
            <div className="tabs-list" role="tablist" aria-label="Открытые вкладки">
              {visibleTabs.map((tab) => (
                <div
                  className={"tab-item" + (tab.id === activeTab?.id ? " active" : "")}
                  key={tab.id}
                  role="presentation"
                >
                  <button
                    className="tab-select"
                    type="button"
                    role="tab"
                    aria-selected={tab.id === activeTab?.id}
                    title={tab.sessionDescription || tab.sessionName}
                    onClick={() => void runOperation(() => window.browser.selectTab(tab.id))}
                  >
                    <span
                      className="session-dot"
                      style={{ backgroundColor: tab.sessionColor }}
                    />
                    <span className="tab-labels">
                      <span className="tab-title">{tab.title || "Новая вкладка"}</span>
                      <span className="tab-session">{tab.sessionName}</span>
                    </span>
                  </button>
                  <button
                    className="tab-close"
                    type="button"
                    aria-label="Закрыть вкладку"
                    title="Закрыть вкладку"
                    onClick={() => void runOperation(() => window.browser.closeTab(tab.id))}
                  >
                    ×
                  </button>
                </div>
              ))}
            </div>
          )}

          <button
            className="new-tab-button"
            type="button"
            onClick={() => void runOperation(() => window.browser.createTab())}
            disabled={snapshot.tabs.length >= MAX_TABS}
            title="Новый аккаунт / вкладка (Ctrl+T)"
            aria-label="Новый аккаунт и вкладка"
          >
            +
          </button>

          <button
            className="downloads-toggle"
            type="button"
            onClick={() => {
              setDownloadsOpen((open) => !open);
              setSessionListOpen(false);
            }}
            aria-expanded={downloadsOpen}
            aria-label={downloadsOpen ? "Скрыть загрузки" : "Показать загрузки"}
            title="Загрузки"
          >
            Загрузки <span>{snapshot.downloads.filter((item) =>
              item.state === "progressing" || item.state === "paused"
            ).length || snapshot.downloads.length}</span>
          </button>

          <button
            className="session-list-button"
            type="button"
            onClick={() => setSessionListOpen((open) => !open)}
            aria-expanded={sessionListOpen}
            aria-label={sessionListOpen ? "Показать вкладки" : "Показать сохранённые аккаунты"}
            title={sessionListOpen ? "Показать вкладки" : "Показать сохранённые аккаунты"}
          >
            {sessionListOpen ? "Вкладки" : "Аккаунты"} <span>{snapshot.sessions.length}</span>
          </button>

          <input
            className="tab-search"
            type="search"
            value={tabSearch}
            onChange={(event) => setTabSearch(event.target.value)}
            placeholder="Найти вкладку или аккаунт"
            aria-label="Поиск вкладок и аккаунтов"
          />
        </div>


        <div className="navigation-bar">
          <button
            className="nav-button"
            type="button"
            disabled={!activeTab?.canGoBack}
            onClick={() => activeTab && void runOperation(() => window.browser.goBack(activeTab.id))}
            title="Назад"
            aria-label="Назад"
          >
            ←
          </button>
          <button
            className="nav-button"
            type="button"
            disabled={!activeTab?.canGoForward}
            onClick={() => activeTab && void runOperation(() => window.browser.goForward(activeTab.id))}
            title="Вперёд"
            aria-label="Вперёд"
          >
            →
          </button>
          <button
            className="nav-button"
            type="button"
            disabled={!activeTab?.url}
            onClick={() => activeTab && void runOperation(() => window.browser.reload(activeTab.id))}
            title="Обновить"
            aria-label="Обновить"
          >
            ↻
          </button>

          {findOpen ? (
            <div className="find-in-page-form" role="search" aria-label="Поиск по странице">
              <input
                ref={findInputRef}
                className="find-in-page-input"
                type="search"
                value={findQuery}
                onChange={(event) => {
                  const value = event.target.value;
                  setFindQuery(value);
                  searchPage(value, { forward: true, findNext: true, matchCase: findMatchCase });
                }}
                onKeyDown={handleFindKeyDown}
                placeholder="Найти на странице"
                aria-label="Текст для поиска на странице"
                spellCheck={false}
              />
              <span className="find-in-page-count" aria-live="polite">
                {findResult?.finalUpdate
                  ? (findResult.matches > 0
                    ? `${findResult.activeMatchOrdinal} из ${findResult.matches}`
                    : "Не найдено")
                  : ""}
              </span>
              <button
                className={"find-option-button" + (findMatchCase ? " active" : "")}
                type="button"
                onClick={() => {
                  const nextValue = !findMatchCase;
                  setFindMatchCase(nextValue);
                  searchPage(findQuery, { forward: true, findNext: true, matchCase: nextValue });
                }}
                title="Учитывать регистр"
                aria-label="Учитывать регистр"
                aria-pressed={findMatchCase}
              >
                Aa
              </button>
              <button
                className="find-option-button"
                type="button"
                onClick={() => moveFind(false)}
                disabled={!findQuery.trim()}
                title="Предыдущее совпадение"
                aria-label="Предыдущее совпадение"
              >
                ↑
              </button>
              <button
                className="find-option-button"
                type="button"
                onClick={() => moveFind(true)}
                disabled={!findQuery.trim()}
                title="Следующее совпадение"
                aria-label="Следующее совпадение"
              >
                ↓
              </button>
              <button
                className="find-close-button"
                type="button"
                onClick={closeFindBar}
                title="Закрыть поиск"
                aria-label="Закрыть поиск"
              >
                ×
              </button>
            </div>
          ) : (
            <>
              <form className="address-form" onSubmit={submitAddress}>
                <span className="address-lock" aria-hidden="true">⌕</span>
                <input
                  ref={addressRef}
                  className="address-input"
                  type="text"
                  value={address}
                  onChange={(event) => setAddress(event.target.value)}
                  onKeyDown={handleAddressKeyDown}
                  placeholder="Введите адрес сайта или поисковый запрос"
                  spellCheck={false}
                  aria-label="Адрес сайта или поисковый запрос"
                />
                {activeTab?.isLoading ? <span className="loading-indicator" /> : null}
                <button className="go-button" type="submit">Перейти</button>
              </form>
              <button
                className="find-toggle-button"
                type="button"
                onClick={openFindBar}
                disabled={!activeTab?.url}
                title="Найти на странице (Ctrl+F)"
                aria-label="Найти на странице"
              >
                Найти
              </button>
            </>
          )}

          <button
            className="session-settings-button"
            type="button"
            disabled={!activeTab}
            onClick={() => activeTab && editSession(activeTab)}
            title="Настройки текущего аккаунта"
          >
            Аккаунт
          </button>
          <div className="zoom-controls" aria-label="Масштаб страницы">
            <button
              className="zoom-button"
              type="button"
              disabled={!activeTab || activeTab.zoomFactor <= 0.25}
              onClick={() => activeTab && void runOperation(() =>
                window.browser.setZoomFactor(activeTab.id, nextZoomFactor(activeTab.zoomFactor, -1))
              )}
              title="Уменьшить масштаб (Ctrl+-)"
              aria-label="Уменьшить масштаб"
            >
              −
            </button>
            <span className="zoom-percent" aria-live="polite">
              {formatZoomPercent(activeTab?.zoomFactor ?? 1)}
            </span>
            <button
              className="zoom-button"
              type="button"
              disabled={!activeTab || activeTab.zoomFactor >= 5}
              onClick={() => activeTab && void runOperation(() =>
                window.browser.setZoomFactor(activeTab.id, nextZoomFactor(activeTab.zoomFactor, 1))
              )}
              title="Увеличить масштаб (Ctrl++)"
              aria-label="Увеличить масштаб"
            >
              +
            </button>
          </div>
        </div>
      </header>

      {downloadsOpen ? (
        <section className="downloads-panel" aria-label="Загрузки">
          <div className="downloads-panel-heading">
            <div>
              <strong>Загрузки</strong>
              <span>{snapshot.downloads.length} в списке</span>
            </div>
            <div className="downloads-panel-actions">
              <button
                type="button"
                disabled={!snapshot.downloads.some((item) =>
                  !item.isActive && (item.state === "completed" || item.state === "cancelled" || item.state === "interrupted")
                )}
                onClick={() => void runOperation(() => window.browser.clearDownloadHistory())}
              >
                Очистить список
              </button>
              <button
                type="button"
                className="downloads-close"
                onClick={() => setDownloadsOpen(false)}
                aria-label="Закрыть список загрузок"
              >
                ×
              </button>
            </div>
          </div>
          {snapshot.downloads.length === 0 ? (
            <p className="downloads-empty">Загрузок пока нет.</p>
          ) : (
            <div className="downloads-list">
              {snapshot.downloads.map((download) => {
                const isActive = download.state === "progressing" || download.state === "paused";
                const progress = download.totalBytes > 0
                  ? Math.min(100, Math.round(download.receivedBytes / download.totalBytes * 100))
                  : null;
                return (
                  <article className="download-item" key={download.id}>
                    <div className="download-item-heading">
                      <span className="download-filename" title={download.filename}>{download.filename}</span>
                      <span className={"download-state " + download.state}>
                        {getDownloadStatusLabel(download.state)}
                      </span>
                    </div>
                    <div className="download-item-meta">
                      <span>{download.origin}</span>
                      <span>Аккаунт: {download.sessionName}</span>
                    </div>
                    {isActive ? (
                      <div className="download-progress">
                        <div className="download-progress-track">
                          <div
                            className={"download-progress-fill" + (progress === null ? " indeterminate" : "")}
                            style={progress === null ? undefined : { width: progress + "%" }}
                          />
                        </div>
                        <span>
                          {formatBytes(download.receivedBytes)}
                          {download.totalBytes > 0 ? " / " + formatBytes(download.totalBytes) : ""}
                        </span>
                      </div>
                    ) : null}
                    {download.errorMessage ? (
                      <p className="download-error">{download.errorMessage}</p>
                    ) : null}
                    <div className="download-item-actions">
                      {isActive ? (
                        <>
                          {download.state === "paused" ? (
                            <button type="button" onClick={() => void runOperation(() => window.browser.downloadAction(download.id, "resume"))}>Продолжить</button>
                          ) : (
                            <button type="button" onClick={() => void runOperation(() => window.browser.downloadAction(download.id, "pause"))}>Пауза</button>
                          )}
                          <button type="button" onClick={() => void runOperation(() => window.browser.downloadAction(download.id, "cancel"))}>Отменить</button>
                        </>
                      ) : null}
                      {download.state === "completed" ? (
                        <>
                          <button type="button" onClick={() => void runOperation(() => window.browser.downloadAction(download.id, "open"))}>Открыть</button>
                          <button type="button" onClick={() => void runOperation(() => window.browser.downloadAction(download.id, "show"))}>Показать в папке</button>
                        </>
                      ) : null}
                      {!isActive ? (
                        <button type="button" className="download-remove" onClick={() => void runOperation(() => window.browser.downloadAction(download.id, "remove"))}>Убрать из списка</button>
                      ) : null}
                    </div>
                  </article>
                );
              })}
            </div>
          )}
          <p className="downloads-footnote">Перед сохранением файла Windows покажет стандартное окно выбора места. Очистка списка не удаляет файлы.</p>
        </section>
      ) : null}

      {snapshot.permissionRequests.length > 0 ? (
        <div className="permission-prompts" role="region" aria-label="Запросы доступа сайтов" aria-live="polite">
          {snapshot.permissionRequests.map((request) => (
            <section className="permission-prompt" key={request.id}>
              <div className="permission-prompt-copy">
                <strong>Сайт запрашивает доступ к устройствам</strong>
                <span className="permission-origin">{request.origin}</span>
                <span>
                  {request.mediaTypes.map((type) => type === "audio" ? "микрофон" : "камеру").join(" и ")}
                  {" · "}
                  аккаунт: {request.sessionName}
                </span>
                <small>Разрешение действует только для этого сайта и аккаунта до закрытия AI Browser.</small>
              </div>
              <div className="permission-prompt-actions">
                <button
                  className="permission-deny"
                  type="button"
                  onClick={() => void runOperation(() => window.browser.respondToPermission(request.id, false))}
                >
                  Запретить
                </button>
                <button
                  className="permission-allow"
                  type="button"
                  onClick={() => void runOperation(() => window.browser.respondToPermission(request.id, true))}
                >
                  Разрешить
                </button>
              </div>
              {request.tabId !== activeTab?.id ? (
                <button
                  className="permission-show-tab"
                  type="button"
                  onClick={() => void runOperation(() => window.browser.selectTab(request.tabId))}
                >
                  Показать вкладку
                </button>
              ) : null}
            </section>
          ))}
        </div>
      ) : null}

      {!activeTab?.url ? (
        <main className="welcome-screen">
          <div className="welcome-content">
            <div className="welcome-mark">AI</div>
            <h1>AI Browser</h1>
            <p>Введите адрес сайта или поисковый запрос в адресную строку.</p>
            <div className="welcome-note">
              Каждая новая вкладка создаёт отдельную постоянную сессию браузера.
            </div>
          </div>
        </main>
      ) : null}

      {activeTab?.errorMessage || operationError ? (
        <div className="status-message" role="status">
          <span>{operationError || activeTab?.errorMessage}</span>
          <button
            type="button"
            onClick={() => {
              setOperationError("");
              if (activeTab) {
                void runOperation(() => window.browser.reload(activeTab.id));
              }
            }}
          >
            Повторить
          </button>
          <button
            className="status-dismiss"
            type="button"
            onClick={() => setOperationError("")}
            aria-label="Скрыть сообщение"
          >
            ×
          </button>
        </div>
      ) : null}

      {sessionEditorOpen && activeTab ? (
        <div
          className="modal-backdrop"
          role="presentation"
          onMouseDown={(event) => {
            if (event.target === event.currentTarget) {
              setSessionEditorOpen(false);
            }
          }}
        >
          <form className="session-dialog" onSubmit={submitSession}>
            <div className="dialog-heading">
              <div>
                <h2>Настройки аккаунта</h2>
                <p>Название и цвет будут общими для вкладок этой сессии.</p>
              </div>
              <button
                className="dialog-close"
                type="button"
                onClick={() => setSessionEditorOpen(false)}
                aria-label="Закрыть"
              >
                ×
              </button>
            </div>

            <label className="field-label">
              Название
              <input
                autoFocus
                maxLength={48}
                value={sessionDraft.sessionName}
                onChange={(event) => setSessionDraft({
                  ...sessionDraft,
                  sessionName: event.target.value
                })}
              />
            </label>

            <label className="field-label">
              Описание
              <textarea
                rows={3}
                maxLength={200}
                value={sessionDraft.sessionDescription}
                onChange={(event) => setSessionDraft({
                  ...sessionDraft,
                  sessionDescription: event.target.value
                })}
                placeholder="Например: рабочий аккаунт"
              />
            </label>

            <div className="field-label">
              Цвет аккаунта
              <div className="color-options">
                {SESSION_COLORS.map((color) => (
                  <button
                    className={"color-option" + (sessionDraft.sessionColor === color ? " selected" : "")}
                    type="button"
                    key={color}
                    style={{ backgroundColor: color }}
                    aria-label={"Выбрать цвет " + color}
                    aria-pressed={sessionDraft.sessionColor === color}
                    onClick={() => setSessionDraft({ ...sessionDraft, sessionColor: color })}
                  />
                ))}
              </div>
            </div>

            <div className="dialog-actions">
              <button className="secondary-button" type="button" onClick={() => setSessionEditorOpen(false)}>
                Отмена
              </button>
              <button className="primary-button" type="submit">Сохранить</button>
            </div>
          </form>
        </div>
      ) : null}
    </div>
  );
}

export default App;
