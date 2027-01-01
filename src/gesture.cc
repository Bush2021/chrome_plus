#include "gesture.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "command_line.h"

namespace {

// Bounds memory when someone wiggles under a large threshold for a long time.
// Typical presses never come close to this before activating.
constexpr size_t kMaxPendingPoints = 1024;
constexpr size_t kInitialPendingCapacity = 128;
constexpr size_t kMaxSuperDragQueryLength = 4000;
constexpr size_t kMaxSuperDragUrlLength = 16384;

constexpr wchar_t kLeftArrow = L'\u2190';
constexpr wchar_t kRightArrow = L'\u2192';
constexpr wchar_t kUpArrow = L'\u2191';
constexpr wchar_t kDownArrow = L'\u2193';

bool IsSpace(wchar_t c) {
  return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

std::wstring_view Trim(std::wstring_view text) {
  while (!text.empty() && IsSpace(text.front())) {
    text.remove_prefix(1);
  }
  while (!text.empty() && IsSpace(text.back())) {
    text.remove_suffix(1);
  }
  return text;
}

// Lowercase ASCII, dropping '-' and '_' so `scroll-up` and `scrollUp` name the
// same action.
std::wstring NormalizeName(std::wstring_view text) {
  std::wstring normalized;
  normalized.reserve(text.size());
  for (const wchar_t c : text) {
    if (c == L'-' || c == L'_') {
      continue;
    }
    normalized.push_back(c >= L'A' && c <= L'Z' ? c + (L'a' - L'A') : c);
  }
  return normalized;
}

bool EqualsIgnoreCase(std::wstring_view a, std::wstring_view b) {
  return NormalizeName(a) == NormalizeName(b);
}

struct ActionInfo {
  const wchar_t* name;
  GestureAction action;
  int command_id;
};

// Command IDs come from chrome/app/chrome_command_ids.h. Actions with a zero
// command ID are handled by mousegesture.cc.
constexpr ActionInfo kActions[] = {
    {L"none", GestureAction::kNone, 0},
    {L"back", GestureAction::kBack, 33000},                    // IDC_BACK
    {L"forward", GestureAction::kForward, 33001},              // IDC_FORWARD
    {L"refresh", GestureAction::kRefresh, 33002},              // IDC_RELOAD
    {L"stopLoading", GestureAction::kStopLoading, 33006},      // IDC_STOP
    {L"scrollUp", GestureAction::kScrollUp, 0},
    {L"scrollDown", GestureAction::kScrollDown, 0},
    {L"scrollToTop", GestureAction::kScrollToTop, 0},
    {L"scrollToBottom", GestureAction::kScrollToBottom, 0},
    {L"switchLeftTab", GestureAction::kSwitchLeftTab, 34017},  // previous tab
    {L"switchRightTab", GestureAction::kSwitchRightTab, 34016},  // next tab
    {L"switchFirstTab", GestureAction::kSwitchFirstTab, 34018},
    {L"switchLastTab", GestureAction::kSwitchLastTab, 34026},
    {L"newTab", GestureAction::kNewTab, 34014},                // IDC_NEW_TAB
    {L"closeTab", GestureAction::kCloseTab, 34015},            // IDC_CLOSE_TAB
    {L"restoreTab", GestureAction::kRestoreTab, 34028},        // IDC_RESTORE_TAB
    {L"closeAllTabs", GestureAction::kCloseAllTabs, 0},
    {L"closeOtherTabs", GestureAction::kCloseOtherTabs, 35023},
    {L"newWindow", GestureAction::kNewWindow, 34000},          // IDC_NEW_WINDOW
    {L"newIncognito", GestureAction::kNewIncognito, 34001},
    {L"closeWindow", GestureAction::kCloseWindow, 34012},
    {L"duplicateTab", GestureAction::kDuplicateTab, 34027},
    {L"toggleFullscreen", GestureAction::kToggleFullscreen, 34030},
    {L"minimizeWindow", GestureAction::kMinimizeWindow, 34046},
    {L"maximizeWindow", GestureAction::kMaximizeWindow, 34047},
    {L"restoreWindow", GestureAction::kRestoreWindow, 34052},
    {L"printPage", GestureAction::kPrintPage, 35003},          // IDC_PRINT
    {L"find", GestureAction::kFind, 37000},                    // IDC_FIND
    {L"zoomIn", GestureAction::kZoomIn, 38001},                // IDC_ZOOM_PLUS
    {L"zoomOut", GestureAction::kZoomOut, 38003},              // IDC_ZOOM_MINUS
    {L"resetZoom", GestureAction::kResetZoom, 38002},          // IDC_ZOOM_NORMAL
    {L"openHistory", GestureAction::kOpenHistory, 40010},
    {L"openDownloads", GestureAction::kOpenDownloads, 40012},
    {L"openOptions", GestureAction::kOpenOptions, 40015},
    {L"openExtensions", GestureAction::kOpenExtensions, 40022},
    {L"copyUrl", GestureAction::kCopyUrl, 34071},              // IDC_COPY_URL
    {L"viewPageSource", GestureAction::kViewPageSource, 35002},
};

GestureBinding BindingFor(std::string pattern, GestureAction action) {
  for (const ActionInfo& info : kActions) {
    if (info.action == action) {
      return GestureBinding{.pattern = std::move(pattern),
                            .action = action,
                            .command_id = info.command_id};
    }
  }
  return GestureBinding{.pattern = std::move(pattern), .action = action};
}

const ActionInfo* FindActionInfo(GestureAction action) {
  for (const ActionInfo& info : kActions) {
    if (info.action == action) {
      return &info;
    }
  }
  return nullptr;
}

bool ParseCommandId(std::wstring_view text, int* command_id) {
  if (text.empty()) {
    return false;
  }
  int value = 0;
  for (const wchar_t c : text) {
    if (c < L'0' || c > L'9') {
      return false;
    }
    value = value * 10 + (c - L'0');
    if (value > 0xFFFF) {
      return false;
    }
  }
  if (value <= 0) {
    return false;
  }
  *command_id = value;
  return true;
}

}  // namespace

GestureRecognizer::GestureRecognizer(double distance_threshold,
                                     double long_gesture_multiplier,
                                     double max_threshold)
    : distance_threshold_(distance_threshold),
      long_gesture_multiplier_(long_gesture_multiplier),
      max_threshold_(max_threshold) {
  points_.reserve(kInitialPendingCapacity);
}

void GestureRecognizer::Reset() {
  active_ = false;
  start_x_ = 0.0;
  start_y_ = 0.0;
  anchor_x_ = 0.0;
  anchor_y_ = 0.0;
  current_x_ = 0.0;
  current_y_ = 0.0;
  pattern_.clear();
  segment_length_ = 0.0;
  points_.clear();
}

void GestureRecognizer::Start(int x, int y) {
  Reset();
  start_x_ = anchor_x_ = current_x_ = static_cast<double>(x);
  start_y_ = anchor_y_ = current_y_ = static_cast<double>(y);
  points_.push_back({static_cast<double>(x), static_cast<double>(y)});
}

char GestureRecognizer::Direction(double delta_x, double delta_y) {
  if (std::abs(delta_x) > std::abs(delta_y)) {
    return delta_x > 0.0 ? 'R' : 'L';
  }
  return delta_y > 0.0 ? 'D' : 'U';
}

GestureMove GestureRecognizer::Move(int x, int y) {
  current_x_ = static_cast<double>(x);
  current_y_ = static_cast<double>(y);
  // Identical consecutive coordinates cannot change replay or segment length,
  // so keep them out of the pre-activation replay buffer.
  if (!active_ &&
      (points_.empty() || points_.back().x != current_x_ ||
       points_.back().y != current_y_)) {
    if (points_.size() >= kMaxPendingPoints) {
      // Drop every second point in place (keeping the first) so the replay
      // shape survives without unbounded growth.
      size_t write = 1;
      for (size_t read = 2; read < points_.size(); read += 2) {
        points_[write++] = points_[read];
      }
      points_.resize(write);
    }
    points_.push_back({current_x_, current_y_});
  }

  // Assign pattern once at return: gesture results are copied on every mouse
  // move, and a turn used to copy it twice.
  GestureMove result;

  const double total_delta_x = current_x_ - start_x_;
  const double total_delta_y = current_y_ - start_y_;
  const double total_distance =
      std::sqrt(total_delta_x * total_delta_x + total_delta_y * total_delta_y);
  result.total_distance = total_distance;

  if (!active_ && total_distance > distance_threshold_) {
    active_ = true;
    result.activated = true;

    // Replay the points gathered before activation with a smaller threshold, so
    // a turn made before crossing the activation threshold is still part of the
    // pattern. FlowMouse only does this when the threshold is at least 10.
    if (distance_threshold_ >= 10.0) {
      const double replay_multiplier =
          distance_threshold_ < 15.0 ? 0.8 : 0.7;
      const double replay_threshold = distance_threshold_ * replay_multiplier;
      pattern_.clear();
      anchor_x_ = start_x_;
      anchor_y_ = start_y_;
      segment_length_ = 0.0;
      for (const GesturePoint& point : points_) {
        const double delta_x = point.x - anchor_x_;
        const double delta_y = point.y - anchor_y_;
        const double distance = std::sqrt(delta_x * delta_x + delta_y * delta_y);
        if (distance > replay_threshold) {
          const char direction = Direction(delta_x, delta_y);
          if (pattern_.empty() || direction != pattern_.back()) {
            pattern_.push_back(direction);
            segment_length_ = distance;
          } else {
            segment_length_ += distance;
          }
          anchor_x_ = point.x;
          anchor_y_ = point.y;
        }
      }
    }

    if (pattern_.empty()) {
      pattern_.push_back(Direction(total_delta_x, total_delta_y));
      anchor_x_ = current_x_;
      anchor_y_ = current_y_;
      segment_length_ = total_distance;
    }

    points_.clear();
    result.direction = pattern_.back();
    result.direction_changed = true;
  }

  if (active_ && !pattern_.empty()) {
    const double delta_x = current_x_ - anchor_x_;
    const double delta_y = current_y_ - anchor_y_;
    const double distance = std::sqrt(delta_x * delta_x + delta_y * delta_y);
    if (distance > distance_threshold_) {
      const char direction = Direction(delta_x, delta_y);
      const char last_direction = pattern_.back();
      if (direction == last_direction) {
        segment_length_ += distance;
        anchor_x_ = current_x_;
        anchor_y_ = current_y_;
      } else {
        const double adaptive_threshold =
            std::min(max_threshold_, distance_threshold_ +
                                         segment_length_ *
                                             long_gesture_multiplier_);
        if (distance > adaptive_threshold) {
          pattern_.push_back(direction);
          result.direction_changed = true;
          result.direction = direction;
          segment_length_ = distance;
          anchor_x_ = current_x_;
          anchor_y_ = current_y_;
        }
      }
    }
  }

  result.pattern = pattern_;
  return result;
}

std::optional<std::string> ParseGesturePattern(std::wstring_view text) {
  text = Trim(text);
  if (text.empty()) {
    return std::nullopt;
  }
  std::string pattern;
  pattern.reserve(text.size());
  for (const wchar_t c : text) {
    switch (c) {
      case L'L':
      case L'l':
      case kLeftArrow:
        pattern.push_back('L');
        break;
      case L'R':
      case L'r':
      case kRightArrow:
        pattern.push_back('R');
        break;
      case L'U':
      case L'u':
      case kUpArrow:
        pattern.push_back('U');
        break;
      case L'D':
      case L'd':
      case kDownArrow:
        pattern.push_back('D');
        break;
      default:
        return std::nullopt;
    }
  }
  return pattern;
}

std::optional<GestureBinding> ParseGestureBinding(std::wstring_view pattern,
                                                  std::wstring_view action) {
  const std::optional<std::string> parsed_pattern =
      ParseGesturePattern(pattern);
  if (!parsed_pattern) {
    return std::nullopt;
  }
  const std::wstring_view value = Trim(action);
  if (value.empty()) {
    return std::nullopt;
  }

  constexpr std::wstring_view kCommandPrefix = L"command:";
  if (value.size() > kCommandPrefix.size() &&
      EqualsIgnoreCase(value.substr(0, kCommandPrefix.size()),
                       kCommandPrefix)) {
    int command_id = 0;
    if (!ParseCommandId(value.substr(kCommandPrefix.size()), &command_id)) {
      return std::nullopt;
    }
    return GestureBinding{.pattern = *parsed_pattern,
                          .action = GestureAction::kCommand,
                          .command_id = command_id};
  }

  const std::wstring normalized = NormalizeName(value);
  for (const ActionInfo& info : kActions) {
    if (normalized == NormalizeName(info.name)) {
      return BindingFor(*parsed_pattern, info.action);
    }
  }
  return std::nullopt;
}

std::vector<GestureBinding> DefaultGestureBindings() {
  // The 16 built-in gestures:
  //   ← back, → forward, ↑ scrollUp, ↓ scrollDown,
  //   ↑← switchLeftTab, ↑→ switchRightTab, →↑ newTab, →↓ refresh,
  //   ↓← restoreTab, ↓→ closeTab, ←↑ closeAllTabs, ←↓ stopLoading,
  //   ↑↓ scrollToBottom, ↓↑ scrollToTop, ←→ closeTab, →← restoreTab.
  return {
      BindingFor("L", GestureAction::kBack),
      BindingFor("R", GestureAction::kForward),
      BindingFor("U", GestureAction::kScrollUp),
      BindingFor("D", GestureAction::kScrollDown),
      BindingFor("UL", GestureAction::kSwitchLeftTab),
      BindingFor("UR", GestureAction::kSwitchRightTab),
      BindingFor("RU", GestureAction::kNewTab),
      BindingFor("RD", GestureAction::kRefresh),
      BindingFor("DL", GestureAction::kRestoreTab),
      BindingFor("DR", GestureAction::kCloseTab),
      BindingFor("LU", GestureAction::kCloseAllTabs),
      BindingFor("LD", GestureAction::kStopLoading),
      BindingFor("UD", GestureAction::kScrollToBottom),
      BindingFor("DU", GestureAction::kScrollToTop),
      BindingFor("LR", GestureAction::kCloseTab),
      BindingFor("RL", GestureAction::kRestoreTab),
  };
}

std::vector<GestureBinding> BuildGestureBindings(
    const std::vector<IniEntry>& overrides) {
  std::vector<GestureBinding> bindings = DefaultGestureBindings();
  for (const IniEntry& entry : overrides) {
    const std::optional<GestureBinding> binding =
        ParseGestureBinding(entry.key, entry.value);
    if (!binding) {
      continue;
    }
    std::erase_if(bindings, [&binding](const GestureBinding& existing) {
      return existing.pattern == binding->pattern;
    });
    if (binding->action != GestureAction::kNone) {
      bindings.push_back(*binding);
    }
  }
  return bindings;
}

const GestureBinding* FindGestureBinding(
    const std::vector<GestureBinding>& bindings,
    std::string_view pattern) {
  for (const GestureBinding& binding : bindings) {
    if (std::string_view(binding.pattern) == pattern) {
      return &binding;
    }
  }
  return nullptr;
}

std::wstring GestureActionName(const GestureBinding& binding) {
  if (binding.action == GestureAction::kCommand) {
    return L"command:" + std::to_wstring(binding.command_id);
  }
  if (const ActionInfo* info = FindActionInfo(binding.action)) {
    return info->name;
  }
  return L"none";
}

std::wstring GesturePatternText(std::string_view pattern) {
  std::wstring text;
  text.reserve(pattern.size());
  for (const char direction : pattern) {
    switch (direction) {
      case 'L':
        text.push_back(kLeftArrow);
        break;
      case 'R':
        text.push_back(kRightArrow);
        break;
      case 'U':
        text.push_back(kUpArrow);
        break;
      case 'D':
        text.push_back(kDownArrow);
        break;
      default:
        text.push_back(static_cast<wchar_t>(direction));
        break;
    }
  }
  return text;
}

namespace {

bool EqualsAsciiIgnoreCase(std::wstring_view a, std::wstring_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    wchar_t x = a[i];
    wchar_t y = b[i];
    if (x >= L'A' && x <= L'Z') {
      x += L'a' - L'A';
    }
    if (y >= L'A' && y <= L'Z') {
      y += L'a' - L'A';
    }
    if (x != y) {
      return false;
    }
  }
  return true;
}

bool StartsWithAsciiIgnoreCase(std::wstring_view text,
                               std::wstring_view prefix) {
  return text.size() >= prefix.size() &&
         EqualsAsciiIgnoreCase(text.substr(0, prefix.size()), prefix);
}

std::optional<SuperDragAction> ParseSuperDragAction(std::wstring_view action) {
  std::wstring_view value = Trim(action);
  if (value.size() >= 2 &&
      ((value.front() == L'"' && value.back() == L'"') ||
       (value.front() == L'\'' && value.back() == L'\''))) {
    value = Trim(value.substr(1, value.size() - 2));
  }
  if (value.empty()) {
    return std::nullopt;
  }
  const std::wstring normalized = NormalizeName(value);
  if (normalized == L"none") {
    return SuperDragAction::kNone;
  }
  if (normalized == L"open" || normalized == L"openlink" ||
      normalized == L"opentab" || normalized == L"openinnewtab" ||
      normalized == L"openinnewwindow") {
    return SuperDragAction::kOpenInNewTab;
  }
  if (normalized == L"search" || normalized == L"searchtab" ||
      normalized == L"searchinnewtab" ||
      normalized == L"searchinnewwindow") {
    return SuperDragAction::kSearchInNewTab;
  }
  return std::nullopt;
}

bool IsQueryWhitespace(wchar_t c) {
  return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'\v' ||
         c == L'\f';
}

}  // namespace

std::optional<SuperDragBinding> ParseSuperDragBinding(std::wstring_view key,
                                                      std::wstring_view action) {
  const std::wstring_view trimmed_key = Trim(key);
  SuperDragKind kind = SuperDragKind::kNone;
  std::wstring_view pattern_part;
  if (trimmed_key.size() > 5 &&
      StartsWithAsciiIgnoreCase(trimmed_key, L"link_")) {
    kind = SuperDragKind::kLink;
    pattern_part = trimmed_key.substr(5);
  } else if (trimmed_key.size() > 5 &&
             StartsWithAsciiIgnoreCase(trimmed_key, L"text_")) {
    kind = SuperDragKind::kText;
    pattern_part = trimmed_key.substr(5);
  } else {
    return std::nullopt;
  }

  const std::optional<std::string> pattern = ParseGesturePattern(pattern_part);
  const std::optional<SuperDragAction> parsed_action =
      ParseSuperDragAction(action);
  if (!pattern || !parsed_action) {
    return std::nullopt;
  }
  return SuperDragBinding{.kind = kind,
                          .pattern = *pattern,
                          .action = *parsed_action};
}

std::vector<SuperDragBinding> DefaultSuperDragBindings() {
  // Same directions as FlowMouse (`→` on a link or on selected text), opening
  // in a new tab.
  return {
      {.kind = SuperDragKind::kLink,
       .pattern = "R",
       .action = SuperDragAction::kOpenInNewTab},
      {.kind = SuperDragKind::kText,
       .pattern = "R",
       .action = SuperDragAction::kSearchInNewTab},
  };
}

std::vector<SuperDragBinding> BuildSuperDragBindings(
    const std::vector<IniEntry>& overrides) {
  std::vector<SuperDragBinding> bindings = DefaultSuperDragBindings();
  for (const IniEntry& entry : overrides) {
    const std::optional<SuperDragBinding> binding =
        ParseSuperDragBinding(entry.key, entry.value);
    if (!binding) {
      continue;
    }
    std::erase_if(bindings, [&binding](const SuperDragBinding& existing) {
      return existing.kind == binding->kind &&
             existing.pattern == binding->pattern;
    });
    if (binding->action != SuperDragAction::kNone) {
      bindings.push_back(*binding);
    }
  }
  return bindings;
}

const SuperDragBinding* FindSuperDragBinding(
    const std::vector<SuperDragBinding>& bindings, SuperDragKind kind,
    std::string_view pattern) {
  for (const SuperDragBinding& binding : bindings) {
    if (binding.kind == kind && binding.pattern == pattern) {
      return &binding;
    }
  }
  return nullptr;
}

std::wstring SuperDragActionName(SuperDragAction action) {
  switch (action) {
    case SuperDragAction::kOpenInNewTab:
      return L"open";
    case SuperDragAction::kSearchInNewTab:
      return L"search";
    default:
      return L"none";
  }
}

bool IsSuperDragUrl(std::wstring_view text) {
  const std::wstring_view url = Trim(text);
  if (url.size() < 8 || url.size() > kMaxSuperDragUrlLength) {
    return false;
  }
  size_t scheme_length = 0;
  if (StartsWithAsciiIgnoreCase(url, L"http://")) {
    scheme_length = 7;
  } else if (StartsWithAsciiIgnoreCase(url, L"https://")) {
    scheme_length = 8;
  } else {
    return false;
  }
  size_t authority_end = url.find_first_of(L"/?#", scheme_length);
  if (authority_end == std::wstring_view::npos) {
    authority_end = url.size();
  }
  if (authority_end == scheme_length) {
    return false;
  }
  for (const wchar_t c : url) {
    if (c <= L' ' || c == 0x7F || c == L'"' || c == L'<' || c == L'>' ||
        c == L'\\') {
      return false;
    }
  }
  return true;
}

std::wstring NormalizeSuperDragQuery(std::wstring_view text) {
  std::wstring result;
  result.reserve(std::min(text.size(), kMaxSuperDragQueryLength));
  bool pending_space = false;
  for (const wchar_t c : text) {
    if (IsQueryWhitespace(c)) {
      if (!result.empty()) {
        pending_space = true;
      }
      continue;
    }
    if (c < L' ' || c == 0x7F) {
      continue;
    }
    if (pending_space) {
      result.push_back(L' ');
      pending_space = false;
    }
    result.push_back(c);
    if (result.size() >= kMaxSuperDragQueryLength) {
      // Never cut a UTF-16 surrogate pair in half.
      const wchar_t last = result.back();
      if (last >= 0xD800 && last <= 0xDBFF) {
        result.pop_back();
      }
      break;
    }
  }
  return result;
}

std::wstring BuildSuperDragCommandArgs(SuperDragAction action,
                                       std::wstring_view value,
                                       const wchar_t* browser_command_line) {
  std::wstring target;
  switch (action) {
    case SuperDragAction::kOpenInNewTab: {
      const std::wstring_view url = Trim(value);
      if (!IsSuperDragUrl(url)) {
        return L"";
      }
      target.assign(url);
      break;
    }
    case SuperDragAction::kSearchInNewTab: {
      std::wstring query = NormalizeSuperDragQuery(value);
      if (query.empty()) {
        return L"";
      }
      target = L"? " + query;
      break;
    }
    default:
      return L"";
  }

  std::wstring args;
  // `--portable` tells Chrome++'s own hook in the helper process to go straight
  // to ExeMain rather than relaunching chrome.exe again. The singleton mutex of
  // the running browser matches on user-data-dir, so the helper hands this
  // command line to it and exits.
  if (browser_command_line) {
    if (GetSwitchValue(browser_command_line, L"--portable").has_value()) {
      args += L"--portable ";
    }
    if (const std::optional<std::wstring> dir =
            GetSwitchValue(browser_command_line, L"--user-data-dir");
        dir.has_value() && !dir->empty()) {
      args += QuoteArgument(L"--user-data-dir=" + *dir);
      args.push_back(L' ');
    }
    if (const std::optional<std::wstring> profile =
            GetSwitchValue(browser_command_line, L"--profile-directory");
        profile.has_value() && !profile->empty()) {
      args += QuoteArgument(L"--profile-directory=" + *profile);
      args.push_back(L' ');
    }
    if (GetSwitchValue(browser_command_line, L"--incognito").has_value()) {
      args += L"--incognito ";
    }
  }
  // No `--new-window` (new browser window) and no `--same-tab` (overwrite
  // active tab): Chromium's USE_EXISTING path opens the URL or search in a new
  // foreground tab of the existing browser window.
  args += L"--no-first-run --no-default-browser-check ";
  args += QuoteArgument(target);
  return args;
}
