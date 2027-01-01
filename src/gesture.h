#ifndef CHROME_PLUS_SRC_GESTURE_H_
#define CHROME_PLUS_SRC_GESTURE_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ini.h"

// A right-button gesture is a sequence of directions in the order the person
// drew them, written as 'L' (left), 'R' (right), 'U' (up) and 'D' (down). This
// follows FlowMouse's model: the recognizer turns the pointer trail into these
// letters, and bindings map a complete pattern to an action. Neither half
// knows what the other does.

struct GesturePoint {
  double x = 0.0;
  double y = 0.0;
};

struct GestureMove {
  bool activated = false;
  bool direction_changed = false;
  char direction = 0;
  std::string pattern;
  double total_distance = 0.0;
};

// The direction-sequence recognizer from FlowMouse's GestureRecognizer:
// activates after moving `distance_threshold` from the press point, replays
// the trail from the press point so movement before activation still counts,
// and requires a longer move to turn after a long segment
// (`distance_threshold + segment_length * long_gesture_multiplier`, capped at
// `max_threshold`). Distances are in pixels.
class GestureRecognizer {
 public:
  GestureRecognizer(double distance_threshold = 20.0,
                    double long_gesture_multiplier = 0.10,
                    double max_threshold = 120.0);

  void Reset();
  void Start(int x, int y);
  GestureMove Move(int x, int y);

  [[nodiscard]] bool IsActive() const { return active_; }
  [[nodiscard]] std::string Pattern() const { return pattern_; }

 private:
  static char Direction(double delta_x, double delta_y);

  double distance_threshold_;
  double long_gesture_multiplier_;
  double max_threshold_;
  bool active_ = false;
  double start_x_ = 0.0;
  double start_y_ = 0.0;
  double anchor_x_ = 0.0;
  double anchor_y_ = 0.0;
  double current_x_ = 0.0;
  double current_y_ = 0.0;
  std::string pattern_;
  double segment_length_ = 0.0;
  // Kept only until activation, for the replay.
  std::vector<GesturePoint> points_;
};

enum class GestureAction {
  kNone,
  kBack,
  kForward,
  kRefresh,
  kStopLoading,
  kScrollUp,
  kScrollDown,
  kScrollToTop,
  kScrollToBottom,
  kSwitchLeftTab,
  kSwitchRightTab,
  kSwitchFirstTab,
  kSwitchLastTab,
  kNewTab,
  kCloseTab,
  kRestoreTab,
  kCloseAllTabs,
  kCloseOtherTabs,
  kNewWindow,
  kNewIncognito,
  kCloseWindow,
  kDuplicateTab,
  kToggleFullscreen,
  kMinimizeWindow,
  kMaximizeWindow,
  kRestoreWindow,
  kPrintPage,
  kFind,
  kZoomIn,
  kZoomOut,
  kResetZoom,
  kOpenHistory,
  kOpenDownloads,
  kOpenOptions,
  kOpenExtensions,
  kCopyUrl,
  kViewPageSource,
  kCommand,
};

struct GestureBinding {
  // Canonical pattern, for example "DR".
  std::string pattern;
  GestureAction action = GestureAction::kNone;
  // Chrome command ID for actions that run a browser command. Zero for
  // actions that need special handling (closing tabs and scrolling).
  int command_id = 0;
};

// Accepts direction letters in either case and the arrows
// ← → ↑ ↓. Returns nullopt for anything else.
std::optional<std::string> ParseGesturePattern(std::wstring_view text);

// Parses a [mousegesture] entry. The action is a name from the action table
// (case-insensitive, `-` and `_` ignored), `none`, or `command:ID`.
std::optional<GestureBinding> ParseGestureBinding(std::wstring_view pattern,
                                                  std::wstring_view action);

// The 16 built-in default gestures.
std::vector<GestureBinding> DefaultGestureBindings();

// The defaults with [mousegesture] entries applied in order. `pattern=none`
// removes a binding; an invalid entry leaves the defaults as they were.
std::vector<GestureBinding> BuildGestureBindings(
    const std::vector<IniEntry>& overrides);

const GestureBinding* FindGestureBinding(
    const std::vector<GestureBinding>& bindings,
    std::string_view pattern);

std::wstring GestureActionName(const GestureBinding& binding);
std::wstring GesturePatternText(std::string_view pattern);

// Left-button super drag over web content (FlowMouse's link and text drag
// gestures). A drag is recognized by the same GestureRecognizer while Chrome's
// native OLE drag runs; on drop over page content a matching binding runs an
// action instead of the native drop. Drops elsewhere stay native.
enum class SuperDragKind {
  kNone,
  kLink,
  kText,
};

enum class SuperDragAction {
  kNone,
  // Open the link (or a selected http/https URL) in a new tab.
  kOpenInNewTab,
  // Search with Chrome's default search engine in a new tab.
  kSearchInNewTab,
};

struct SuperDragBinding {
  SuperDragKind kind = SuperDragKind::kNone;
  std::string pattern;
  SuperDragAction action = SuperDragAction::kNone;
};

// Parses a [superdrag] entry such as key `link_R` (or `text_→`) and value
// `open`, `openLink`, `openTab`, `openInNewTab`, `search`, `searchTab`,
// `searchInNewTab`, or `none` (legacy `openInNewWindow` / `searchInNewWindow`
// are accepted and also open in a new tab).
std::optional<SuperDragBinding> ParseSuperDragBinding(std::wstring_view key,
                                                      std::wstring_view action);

// FlowMouse's directions (`→` for link open and text search), opening in a new
// tab for Chrome++.
std::vector<SuperDragBinding> DefaultSuperDragBindings();

// Defaults with [superdrag] overrides in order. `...=none` removes a binding;
// an invalid entry leaves the existing bindings alone.
std::vector<SuperDragBinding> BuildSuperDragBindings(
    const std::vector<IniEntry>& overrides);

const SuperDragBinding* FindSuperDragBinding(
    const std::vector<SuperDragBinding>& bindings, SuperDragKind kind,
    std::string_view pattern);

std::wstring SuperDragActionName(SuperDragAction action);

// True only for plain http:// or https:// URLs without whitespace or control
// characters. Links with other schemes (javascript:, file:, ...) are never
// opened in a new tab by super drag.
bool IsSuperDragUrl(std::wstring_view text);

// Collapses whitespace and line breaks into single spaces, drops control
// characters and caps the length so command lines stay small.
std::wstring NormalizeSuperDragQuery(std::wstring_view text);

// Arguments after chrome.exe to open `value` in a new tab of the running
// browser window. Profile switches from `browser_command_line` are preserved
// so the running browser process receives the launch; omitting `--new-window`
// and `--same-tab` makes Chromium append a foreground tab instead of creating
// a window or overwriting the active tab. For kSearchInNewTab `value` becomes
// `"? <query>"`, Chromium's command-line form for the default search engine.
// Returns empty when `value` or `action` is not usable.
std::wstring BuildSuperDragCommandArgs(SuperDragAction action,
                                       std::wstring_view value,
                                       const wchar_t* browser_command_line);

#endif  // CHROME_PLUS_SRC_GESTURE_H_
