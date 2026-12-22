#ifndef CHROME_PLUS_SRC_APPID_H_
#define CHROME_PLUS_SRC_APPID_H_

#include <string_view>

// Web app IDs ("<base>._crx_<app id>[.<profile>]", see
// GenerateApplicationNameFromAppId in
// chrome/browser/web_applications/web_app_helpers.cc) keep Chrome's value, so
// each app keeps its own taskbar group and matches the shortcuts Chrome
// creates for it. Everything else (browser windows of every profile, DevTools,
// picture-in-picture, `--app=<url>` windows) shares this copy's ID. An
// `--app=<url>` ID ("<base>.<host>_<path>", GenerateApplicationNameFromURL)
// has no marker to tell it from a browser ID, and Chrome creates no shortcut
// for it.
inline bool IsWebAppId(std::wstring_view id) {
  const auto dot = id.find(L'.');
  return dot != std::wstring_view::npos &&
         id.substr(dot + 1).starts_with(L"_crx_");
}

void SetAppId();

#endif  // CHROME_PLUS_SRC_APPID_H_
