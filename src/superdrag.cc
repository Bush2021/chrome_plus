#include "superdrag.h"

#include <windows.h>

#include <ole2.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "chromewindow.h"
#include "command_line.h"
#include "config.h"
#include "debuglog.h"
#include "gesture.h"
#include "gesturevisual.h"
#include "hooks.h"
#include "utils.h"

namespace {

constexpr int kDefaultDpi = 96;
constexpr double kLongGestureMultiplier = 0.10;
constexpr double kMaxThreshold = 120.0;

// Selected text can be huge; a search query of a few thousand characters is
// plenty, while Chromium's own search URL builder handles the rest.
constexpr size_t kMaxReadChars = 8192;

constexpr UINT kLaunchMessage = WM_APP + 0x5A;
constexpr wchar_t kMessageClassName[] = L"ChromePlusSuperDragMessages";

// Marks our own IDropTarget proxies so MyRegisterDragDrop never wraps one twice.
// {8E6F4C21-9B3A-4D7E-A5C1-2F9B6D4E8A10}
constexpr GUID kProxyTargetIid = {0x8e6f4c21,
                                  0x9b3a,
                                  0x4d7e,
                                  {0xa5, 0xc1, 0x2f, 0x9b, 0x6d, 0x4e,
                                   0x8a, 0x10}};

decltype(&::DoDragDrop) RawDoDragDrop = nullptr;
decltype(&::RegisterDragDrop) RawRegisterDragDrop = nullptr;

struct PendingLaunch {
  SuperDragAction action = SuperDragAction::kNone;
  std::wstring value;
};

struct SuperDragState {
  bool active = false;     // Inside DoDragDrop tracking a candidate drag.
  bool cancelled = false;  // Esc or source cancelled this drag.
  bool handled = false;    // Drop was handled by super drag.
  DWORD thread_id = 0;
  SuperDragKind kind = SuperDragKind::kNone;
  std::wstring url;        // For kLink.
  std::wstring text;       // For kText (raw; normalized when building launch).
  HWND root = nullptr;
  HWND content = nullptr;
  bool has_last_point = false;
  POINT last_point{};
  GestureRecognizer recognizer;
  PendingLaunch pending;
  bool ready_logged = false;
  bool reject_logged = false;
};

SuperDragState state;
std::vector<SuperDragBinding> bindings;
HWND message_window = nullptr;
std::wstring taint_format_name = L"chromium/x-renderer-taint";

bool IsWebContentWindow(HWND hwnd) {
  if (!hwnd) {
    return false;
  }
  wchar_t buffer[64] = {};
  const int length = ::GetClassNameW(hwnd, buffer, 64);
  constexpr wchar_t kRenderWidgetClass[] = L"Chrome_RenderWidgetHostHWND";
  constexpr size_t kLength = sizeof(kRenderWidgetClass) / sizeof(wchar_t) - 1;
  return length == static_cast<int>(kLength) &&
         std::wstring_view(buffer, static_cast<size_t>(length)) ==
             kRenderWidgetClass;
}

int WindowDpi(HWND hwnd) {
  using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
  static const auto get_dpi = reinterpret_cast<GetDpiForWindowFn>(
      ::GetProcAddress(::GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
  const UINT dpi = get_dpi ? get_dpi(hwnd) : 0;
  return dpi ? static_cast<int>(dpi) : kDefaultDpi;
}

bool IsOnUiThread() {
  return state.thread_id != 0 && ::GetCurrentThreadId() == state.thread_id;
}

FORMATETC MakeHGlobalFormat(UINT cf_format) {
  FORMATETC format{};
  format.cfFormat = static_cast<CLIPFORMAT>(cf_format);
  format.ptd = nullptr;
  format.dwAspect = DVASPECT_CONTENT;
  format.lindex = -1;
  format.tymed = TYMED_HGLOBAL;
  return format;
}

bool HasFormat(IDataObject* data_object, UINT cf_format) {
  FORMATETC format = MakeHGlobalFormat(cf_format);
  return data_object && data_object->QueryGetData(&format) == S_OK;
}

// Reads a NUL-terminated HGLOBAL string bounded by GlobalSize, then releases
// the STGMEDIUM. Safe with or without a trailing NUL.
std::wstring ReadHGlobalText(IDataObject* data_object, UINT cf_format) {
  std::wstring result;
  if (!data_object) {
    return result;
  }
  FORMATETC format = MakeHGlobalFormat(cf_format);
  STGMEDIUM medium{};
  const HRESULT hr = data_object->GetData(&format, &medium);
  if (FAILED(hr)) {
    return result;
  }
  if (medium.tymed == TYMED_HGLOBAL && medium.hGlobal) {
    const SIZE_T bytes = ::GlobalSize(medium.hGlobal);
    if (bytes >= sizeof(wchar_t)) {
      void* raw = ::GlobalLock(medium.hGlobal);
      if (raw) {
        const wchar_t* text = static_cast<const wchar_t*>(raw);
        const size_t capacity =
            bytes / sizeof(wchar_t) < kMaxReadChars * 8
                ? bytes / sizeof(wchar_t)
                : kMaxReadChars * 8;
        size_t length = 0;
        while (length < capacity && text[length] != L'\0') {
          ++length;
        }
        result.assign(text, length);
        ::GlobalUnlock(medium.hGlobal);
      }
    }
  }
  ::ReleaseStgMedium(&medium);
  return result;
}

std::wstring ReadUrl(IDataObject* data_object) {
  // CFSTR_INETURLW ("UniformResourceLocatorW") and CFSTR_INETURLA.
  const UINT wide_url = ::RegisterClipboardFormatW(L"UniformResourceLocatorW");
  if (HasFormat(data_object, wide_url)) {
    return ReadHGlobalText(data_object, wide_url);
  }
  // Fallback: CFSTR_INETURLA (ANSI URL), rarely needed as Chrome sets both.
  const UINT ansi_url = ::RegisterClipboardFormatW(L"UniformResourceLocator");
  if (!HasFormat(data_object, ansi_url)) {
    return L"";
  }
  FORMATETC format = MakeHGlobalFormat(ansi_url);
  STGMEDIUM medium{};
  const HRESULT hr = data_object->GetData(&format, &medium);
  std::wstring result;
  if (SUCCEEDED(hr)) {
    if (medium.tymed == TYMED_HGLOBAL && medium.hGlobal) {
      const SIZE_T bytes = ::GlobalSize(medium.hGlobal);
      const void* raw = ::GlobalLock(medium.hGlobal);
      if (raw && bytes > 0) {
        const int length = ::MultiByteToWideChar(
            CP_ACP, 0, static_cast<const char*>(raw),
            static_cast<int>(bytes), nullptr, 0);
        if (length > 0) {
          result.resize(static_cast<size_t>(length), L'\0');
          ::MultiByteToWideChar(CP_ACP, 0, static_cast<const char*>(raw),
                                static_cast<int>(bytes), result.data(),
                                length);
          const size_t nul = result.find(L'\0');
          if (nul != std::wstring::npos) {
            result.resize(nul);
          }
        }
      }
      if (raw) {
        ::GlobalUnlock(medium.hGlobal);
      }
    }
    ::ReleaseStgMedium(&medium);
  }
  return result;
}

void SamplePoint(POINT pt) {
  if (!state.active || state.cancelled || !IsOnUiThread()) {
    return;
  }
  if (state.has_last_point && state.last_point.x == pt.x &&
      state.last_point.y == pt.y) {
    return;
  }
  state.has_last_point = true;
  state.last_point = pt;

  const GestureMove move = state.recognizer.Move(pt.x, pt.y);
  if (move.activated) {
    ShowGestureTrail();
    DebugLog("Super drag at {}: gesture started", pt);
  }
  if (state.active) {
    AddGestureTrailPoint(pt);
  }
}

bool IsSameProcessWindow(HWND hwnd) {
  if (!hwnd) {
    return false;
  }
  DWORD pid = 0;
  ::GetWindowThreadProcessId(hwnd, &pid);
  return pid == ::GetCurrentProcessId();
}

// Pure check: decides whether the current drag over `cursor_position` would be
// taken over by a super drag binding. Does not change the drag state, so OLE
// can ask this from DragEnter/DragOver to keep the drop effect alive; the
// actual take-over happens in CommitDrop once OLE (or the source) commits.
bool FindDropCandidate(POINTL cursor_position, DWORD key_state,
                       PendingLaunch* candidate_out,
                       const wchar_t** reject = nullptr) {
  const auto fail = [reject](const wchar_t* reason) {
    if (reject) {
      *reject = reason;
    }
    return false;
  };
  if (!state.active || state.cancelled || state.handled || !IsOnUiThread()) {
    return fail(L"inactive");
  }
  if (!state.recognizer.IsActive()) {
    return fail(L"not-active");
  }
  // Ctrl is an explicit native drag intent (e.g. copy); respect it.
  if ((key_state & MK_CONTROL) != 0) {
    return fail(L"ctrl");
  }

  // Only drops over page content on Chrome's web area, matching FlowMouse's
  // DOM drop listener. Dropping onto the tab strip, bookmark bar or toolbar
  // keeps Chrome's native behavior (bookmark, move tab, ...). The gesture trail
  // overlay is a layered WS_EX_TRANSPARENT window, so WindowFromPoint skips it.
  const POINT screen_point{cursor_position.x, cursor_position.y};
  const HWND under = ::WindowFromPoint(screen_point);
  if (!IsWebContentWindow(under)) {
    return fail(L"not-web-content");
  }
  if (!IsSameProcessWindow(under)) {
    return fail(L"other-process");
  }

  const std::string pattern = state.recognizer.Pattern();
  const SuperDragBinding* binding =
      FindSuperDragBinding(bindings, state.kind, pattern);
  if (!binding || binding->action == SuperDragAction::kNone) {
    return fail(L"no-binding");
  }

  PendingLaunch candidate;
  candidate.action = binding->action;
  if (state.kind == SuperDragKind::kLink) {
    // Opening uses the link URL; searching a link searches its URL text.
    candidate.value = state.url;
  } else if (state.kind == SuperDragKind::kText) {
    candidate.value = state.text;
    if (candidate.action == SuperDragAction::kOpenInNewTab &&
        !IsSuperDragUrl(candidate.value)) {
      candidate.action = SuperDragAction::kSearchInNewTab;
    }
  } else {
    return fail(L"no-kind");
  }

  // Validate without side effects before taking over the drop.
  if (BuildSuperDragCommandArgs(candidate.action, candidate.value,
                                ::GetCommandLineW())
          .empty()) {
    return fail(L"invalid-value");
  }

  *candidate_out = std::move(candidate);
  return true;
}

void CommitDrop(PendingLaunch candidate) {
  state.pending = std::move(candidate);
  state.handled = true;
  EndGestureTrail();
}

// Logs a committed super drag for both the IDropTarget and IDropSource paths.
void LogCommittedDrop(const PendingLaunch& candidate) {
  DebugLog("Super drag {} on {}: {}", GesturePatternText(state.recognizer.Pattern()),
           state.kind == SuperDragKind::kLink ? L"link" : L"text",
           SuperDragActionName(candidate.action));
}

// Drop effect reported while a super drag candidate is over page content. Any
// non-NONE effect keeps the current OLE drop target alive so OLE calls Drop()
// on release; without it Chrome's same-page drag ends with DragLeave().
DWORD SuperDragDropEffect() {
  // A mask covering the usual operations so OLE's own `&= ok_effects` never
  // masks it to DROPEFFECT_NONE whichever single effect the source allowed.
  return DROPEFFECT_COPY | DROPEFFECT_LINK;
}

void LaunchPending(const PendingLaunch& request) {
  const std::wstring args =
      BuildSuperDragCommandArgs(request.action, request.value,
                                ::GetCommandLineW());
  if (args.empty()) {
    return;
  }
  const std::wstring exe = GetExePath();
  if (exe.empty()) {
    return;
  }
  std::wstring command_line = QuoteArgument(exe);
  command_line.push_back(L' ');
  command_line.append(args);

  DebugLog("Super drag: open in new tab ({})",
           SuperDragActionName(request.action));

  STARTUPINFOW startup_info{.cb = sizeof(STARTUPINFOW)};
  PROCESS_INFORMATION process_info{};
  if (::CreateProcessW(exe.c_str(), command_line.data(), nullptr, nullptr,
                       FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                       &startup_info, &process_info)) {
    ::CloseHandle(process_info.hThread);
    ::CloseHandle(process_info.hProcess);
  } else {
    DebugLog("Super drag: CreateProcessW failed with error {}",
             ::GetLastError());
  }
}

LRESULT CALLBACK MessageWindowProc(HWND hwnd, UINT message, WPARAM wParam,
                                   LPARAM lParam) {
  if (message == kLaunchMessage) {
    auto* request = reinterpret_cast<PendingLaunch*>(lParam);
    if (request) {
      LaunchPending(*request);
      delete request;
    }
    return 0;
  }
  return ::DefWindowProcW(hwnd, message, wParam, lParam);
}

bool EnsureMessageWindow() {
  if (message_window && ::IsWindow(message_window)) {
    return true;
  }
  static const bool registered = [] {
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = MessageWindowProc;
    window_class.hInstance =
        reinterpret_cast<HINSTANCE>(::GetModuleHandleW(nullptr));
    window_class.lpszClassName = kMessageClassName;
    if (::RegisterClassExW(&window_class)) {
      return true;
    }
    return ::GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  }();
  if (!registered) {
    return false;
  }
  message_window = ::CreateWindowExW(
      0, kMessageClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
      reinterpret_cast<HINSTANCE>(::GetModuleHandleW(nullptr)), nullptr);
  return message_window != nullptr;
}

void QueueLaunch(PendingLaunch pending) {
  if (pending.action == SuperDragAction::kNone || pending.value.empty()) {
    return;
  }
  auto* request = new PendingLaunch(std::move(pending));
  if (EnsureMessageWindow() &&
      ::PostMessageW(message_window, kLaunchMessage, 0,
                     reinterpret_cast<LPARAM>(request))) {
    return;
  }
  // Fallback when message-only window could not be posted to: run directly,
  // DoDragDrop has already returned so the OLE loop is unwound.
  LaunchPending(*request);
  delete request;
}

void ResetState() {
  EndGestureTrail();
  state.active = false;
  state.cancelled = false;
  state.handled = false;
  state.kind = SuperDragKind::kNone;
  state.url.clear();
  state.text.clear();
  state.root = nullptr;
  state.content = nullptr;
  state.has_last_point = false;
  state.last_point = {};
  state.recognizer.Reset();
  state.pending = {};
  state.ready_logged = false;
  state.reject_logged = false;
}

class DropSourceProxy final : public IDropSource {
 public:
  explicit DropSourceProxy(IDropSource* inner) : inner_(inner) {
    ref_count_ = 1;
    inner_->AddRef();
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,
                                           void** object) override {
    if (!object) {
      return E_POINTER;
    }
    if (iid == IID_IUnknown || iid == IID_IDropSource) {
      *object = static_cast<IDropSource*>(this);
      AddRef();
      return S_OK;
    }
    // Transparently forward other interfaces (e.g. IDropSourceNotify) to the
    // real drop source so OLE still delivers notifications Chrome uses.
    return inner_->QueryInterface(iid, object);
  }

  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(::InterlockedIncrement(&ref_count_));
  }

  ULONG STDMETHODCALLTYPE Release() override {
    const LONG count = ::InterlockedDecrement(&ref_count_);
    if (count == 0) {
      delete this;
    }
    return static_cast<ULONG>(count);
  }

  HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape_pressed,
                                              DWORD key_state) override {
    const HRESULT result = inner_->QueryContinueDrag(escape_pressed, key_state);
    if (state.active && IsOnUiThread()) {
      if (escape_pressed || result == DRAGDROP_S_CANCEL) {
        state.cancelled = true;
        EndGestureTrail();
      } else if (SUCCEEDED(result)) {
        // Includes DRAGDROP_S_DROP (button released) — sample the last point
        // before OLE calls the target's Drop().
        POINT pt{};
        if (::GetCursorPos(&pt)) {
          SamplePoint(pt);
          // Resolve from the source on release as well. OLE only calls
          // IDropTarget::Drop() when the last DragOver effect was not
          // DROPEFFECT_NONE, and Chrome reports no drop effect for a same-page
          // drag (DragController refuses to load a URL the page dragged
          // itself). Returning DRAGDROP_S_CANCEL makes OLE end the loop
          // without invoking Drop and without native navigation.
          if (result == DRAGDROP_S_DROP && !state.handled) {
            PendingLaunch candidate;
            const POINTL cursor{pt.x, pt.y};
            if (FindDropCandidate(cursor, key_state, &candidate)) {
              LogCommittedDrop(candidate);
              CommitDrop(std::move(candidate));
              return DRAGDROP_S_CANCEL;
            }
          }
        }
      }
    }
    return result;
  }

  HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD effect) override {
    return inner_->GiveFeedback(effect);
  }

 private:
  ~DropSourceProxy() {
    if (inner_) {
      inner_->Release();
    }
  }

  IDropSource* inner_ = nullptr;
  LONG ref_count_ = 1;
};

class DropTargetProxy final : public IDropTarget {
 public:
  explicit DropTargetProxy(IDropTarget* inner) : inner_(inner) {
    ref_count_ = 1;
    inner_->AddRef();
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,
                                           void** object) override {
    if (!object) {
      return E_POINTER;
    }
    if (iid == IID_IUnknown || iid == IID_IDropTarget || iid == kProxyTargetIid) {
      *object = static_cast<IDropTarget*>(this);
      AddRef();
      return S_OK;
    }
    *object = nullptr;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override {
    return static_cast<ULONG>(::InterlockedIncrement(&ref_count_));
  }

  ULONG STDMETHODCALLTYPE Release() override {
    const LONG count = ::InterlockedDecrement(&ref_count_);
    if (count == 0) {
      delete this;
    }
    return static_cast<ULONG>(count);
  }

  HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data_object,
                                      DWORD key_state,
                                      POINTL cursor_position,
                                      DWORD* effect) override {
    const HRESULT result = inner_->DragEnter(
        data_object, key_state, cursor_position, effect);
    if (state.active && IsOnUiThread()) {
      SamplePoint(POINT{cursor_position.x, cursor_position.y});
      PendingLaunch candidate;
      if (effect && FindDropCandidate(cursor_position, key_state, &candidate)) {
        // Report a valid drop effect so OLE keeps the target and calls Drop()
        // on release. Chrome's own result is DROPEFFECT_NONE for same-page
        // drags, which would make OLE call DragLeave and never Drop.
        *effect = SuperDragDropEffect();
      }
    }
    return result;
  }

  HRESULT STDMETHODCALLTYPE DragOver(DWORD key_state, POINTL cursor_position,
                                     DWORD* effect) override {
    const HRESULT result =
        inner_->DragOver(key_state, cursor_position, effect);
    if (state.active && IsOnUiThread()) {
      SamplePoint(POINT{cursor_position.x, cursor_position.y});
      PendingLaunch candidate;
      const wchar_t* reject = nullptr;
      if (effect &&
          FindDropCandidate(cursor_position, key_state, &candidate, &reject)) {
        *effect = SuperDragDropEffect();
        if (!state.ready_logged) {
          state.ready_logged = true;
          const POINT ready_point{cursor_position.x, cursor_position.y};
          DebugLog("Super drag: drop target ready at {}", ready_point);
        }
      } else if (!state.reject_logged && state.recognizer.IsActive() &&
                 reject && !state.handled && !state.cancelled) {
        state.reject_logged = true;
        DebugLog("Super drag: waiting to resolve ({})", reject);
      }
    }
    return result;
  }

  HRESULT STDMETHODCALLTYPE DragLeave() override {
    return inner_->DragLeave();
  }

  HRESULT STDMETHODCALLTYPE Drop(IDataObject* data_object, DWORD key_state,
                                 POINTL cursor_position,
                                 DWORD* effect) override {
    PendingLaunch candidate;
    if (FindDropCandidate(cursor_position, key_state, &candidate)) {
      if (effect) {
        *effect = DROPEFFECT_NONE;
      }
      LogCommittedDrop(candidate);
      CommitDrop(std::move(candidate));
      return S_OK;
    }
    return inner_->Drop(data_object, key_state, cursor_position, effect);
  }

 private:
  ~DropTargetProxy() {
    if (inner_) {
      inner_->Release();
    }
  }

  IDropTarget* inner_ = nullptr;
  LONG ref_count_ = 1;
};

bool HasAnyBindingFor(SuperDragKind kind) {
  for (const SuperDragBinding& binding : bindings) {
    if (binding.kind == kind && binding.action != SuperDragAction::kNone) {
      return true;
    }
  }
  return false;
}

HRESULT WINAPI MyDoDragDrop(IDataObject* data_object,
                            IDropSource* drop_source, DWORD ok_effects,
                            DWORD* effect) {
  // Only intercept page-originated drags on the browser UI thread. Bookmark bar
  // drags, tab drags, downloads and cross-thread OLE calls pass straight through.
  const UINT taint_format =
      ::RegisterClipboardFormatW(taint_format_name.c_str());
  if (!state.active && ::GetCurrentThreadId() == state.thread_id &&
      data_object && drop_source && effect &&
      HasFormat(data_object, taint_format)) {
    SuperDragKind kind = SuperDragKind::kNone;
    std::wstring url;
    std::wstring text;
    if (HasAnyBindingFor(SuperDragKind::kLink)) {
      const UINT url_format =
          ::RegisterClipboardFormatW(L"UniformResourceLocatorW");
      if (HasFormat(data_object, url_format)) {
        url = ReadUrl(data_object);
        if (IsSuperDragUrl(url)) {
          kind = SuperDragKind::kLink;
        }
      }
    }
    if (kind == SuperDragKind::kNone &&
        HasAnyBindingFor(SuperDragKind::kText)) {
      if (HasFormat(data_object, CF_UNICODETEXT)) {
        std::wstring candidate = ReadHGlobalText(data_object, CF_UNICODETEXT);
        if (!NormalizeSuperDragQuery(candidate).empty()) {
          kind = SuperDragKind::kText;
          text = std::move(candidate);
        }
      }
    }

    POINT start{};
    HWND content = nullptr;
    if (kind != SuperDragKind::kNone && ::GetCursorPos(&start)) {
      content = ::WindowFromPoint(start);
      if (!IsWebContentWindow(content)) {
        content = nullptr;
      }
    }

    if (content) {
      const HWND root = ::GetAncestor(content, GA_ROOT);
      const int dpi = WindowDpi(content);
      const double scale = static_cast<double>(dpi) / kDefaultDpi;

      state.active = true;
      state.cancelled = false;
      state.handled = false;
      state.kind = kind;
      state.url = std::move(url);
      state.text = std::move(text);
      state.root = root;
      state.content = content;
      state.has_last_point = true;
      state.last_point = start;
      state.pending = {};
      state.ready_logged = false;
      state.reject_logged = false;
      state.recognizer =
          GestureRecognizer(GetConfig().gesture_distance * scale,
                            kLongGestureMultiplier, kMaxThreshold * scale);
      state.recognizer.Start(start.x, start.y);
      StartGestureTrail(root, content, dpi, start);

      // Heap-allocated COM object with private destructor: references are held
      // by this pointer and by OLE until balanced, never on the stack.
      auto* heap_proxy = new DropSourceProxy(drop_source);
      const HRESULT result =
          RawDoDragDrop(data_object, heap_proxy, ok_effects, effect);
      heap_proxy->Release();

      const bool handled = state.handled;
      PendingLaunch pending = state.pending;
      ResetState();

      if (handled) {
        if (effect) {
          *effect = DROPEFFECT_NONE;
        }
        QueueLaunch(std::move(pending));
        // Tell Chromium the native loop ended without a drop: it then reports
        // DragOperation::kNone to the source renderer (no navigation, no text
        // move, source dragend sees dropEffect = "none").
        return DRAGDROP_S_CANCEL;
      }
      return result;
    }
  }
  return RawDoDragDrop(data_object, drop_source, ok_effects, effect);
}

HRESULT WINAPI MyRegisterDragDrop(HWND hwnd, IDropTarget* target) {
  if (!target || !hwnd || !IsChromeWindow(hwnd)) {
    return RawRegisterDragDrop(hwnd, target);
  }
  void* existing_proxy = nullptr;
  if (SUCCEEDED(target->QueryInterface(kProxyTargetIid, &existing_proxy)) &&
      existing_proxy) {
    static_cast<IUnknown*>(existing_proxy)->Release();
    return RawRegisterDragDrop(hwnd, target);
  }

  IDropTarget* proxy = new DropTargetProxy(target);
  const HRESULT result = RawRegisterDragDrop(hwnd, proxy);
  proxy->Release();
  if (SUCCEEDED(result)) {
    DebugLog("Super drag: wrapped drop target {}",
             reinterpret_cast<intptr_t>(hwnd));
  }
  return result;
}

}  // namespace

void SuperDrag() {
  if (!GetConfig().super_drag) {
    return;
  }
  bindings = BuildSuperDragBindings(GetConfig().superdrag);
  const bool any_enabled =
      HasAnyBindingFor(SuperDragKind::kLink) ||
      HasAnyBindingFor(SuperDragKind::kText);
  DebugLog("Super drag: {} bindings, enabled={}", bindings.size(),
           any_enabled ? 1 : 0);
  if (!any_enabled) {
    return;
  }
  state.thread_id = ::GetCurrentThreadId();
  state.recognizer = GestureRecognizer();
  InstallHooks(L"SuperDrag",
               {{L"ole32.dll", "DoDragDrop", RawDoDragDrop, MyDoDragDrop},
                {L"ole32.dll", "RegisterDragDrop", RawRegisterDragDrop,
                 MyRegisterDragDrop}});
}

bool IsSuperDragInProgress() {
  return state.active;
}
