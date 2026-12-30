#include "uia_tree.h"

#include <uiautomation.h>
#include <wrl/client.h>

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

std::optional<std::wstring> GetElementClass(const UiaElement& element) {
  BSTR text = nullptr;
  if (!element || FAILED(element->get_CurrentClassName(&text))) {
    return std::nullopt;
  }
  std::wstring class_name(text ? text : L"", SysStringLen(text));
  SysFreeString(text);
  return class_name;
}

bool HasClass(const UiaElement& element,
              std::initializer_list<std::wstring_view> classes) {
  const auto class_name = GetElementClass(element);
  return class_name && std::ranges::contains(classes, *class_name);
}

std::optional<std::wstring> GetStringProperty(const UiaElement& element,
                                              PROPERTYID property_id) {
  ScopedVariant property;
  if (!element ||
      FAILED(element->GetCurrentPropertyValue(property_id, property.Ptr())) ||
      property.Ref().vt != VT_BSTR || !property.Ref().bstrVal) {
    return std::nullopt;
  }
  return std::wstring(property.Ref().bstrVal);
}

bool HasArea(const UiaElement& element) {
  RECT rect;
  return element && SUCCEEDED(element->get_CurrentBoundingRectangle(&rect)) &&
         !IsRectEmpty(&rect);
}

bool ContainsPoint(const UiaElement& element, POINT pt) {
  RECT rect;
  return element && SUCCEEDED(element->get_CurrentBoundingRectangle(&rect)) &&
         PtInRect(&rect, pt);
}

bool HasNativeWindowHandle(const UiaElement& element) {
  UIA_HWND native_window = nullptr;
  return element &&
         SUCCEEDED(element->get_CurrentNativeWindowHandle(&native_window)) &&
         native_window;
}

bool IsContentBoundary(const UiaElement& element,
                       std::wstring_view class_name) {
  constexpr std::wstring_view kContentViews[] = {L"MultiContentsView",
                                                 L"WebView", L"ContentsWebView",
                                                 L"WebUIToolbarWebView"};
  return std::ranges::contains(kContentViews, class_name) ||
         HasNativeWindowHandle(element);
}

UiaElement GetParent(IUIAutomationTreeWalker* walker,
                     const UiaElement& element) {
  UiaElement parent;
  if (FAILED(walker->GetParentElement(element.Get(),
                                      parent.ReleaseAndGetAddressOf()))) {
    return nullptr;
  }
  return parent;
}

std::vector<UiaElement> GetChildren(IUIAutomationTreeWalker* walker,
                                    const UiaElement& element) {
  std::vector<UiaElement> children;
  UiaElement child;
  HRESULT hr = walker->GetFirstChildElement(element.Get(),
                                            child.ReleaseAndGetAddressOf());
  while (SUCCEEDED(hr) && child) {
    UiaElement next;
    hr = walker->GetNextSiblingElement(child.Get(),
                                       next.ReleaseAndGetAddressOf());
    children.push_back(std::exchange(child, std::move(next)));
  }
  return children;
}

UiaElement FindSibling(IUIAutomationTreeWalker* walker,
                       const UiaElement& element,
                       std::initializer_list<std::wstring_view> classes) {
  for (const auto step :
       {&IUIAutomationTreeWalker::GetNextSiblingElement,
        &IUIAutomationTreeWalker::GetPreviousSiblingElement}) {
    UiaElement current = element;
    while (current) {
      UiaElement sibling;
      if (FAILED((walker->*step)(current.Get(),
                                 sibling.ReleaseAndGetAddressOf()))) {
        break;
      }
      if (HasClass(sibling, classes)) {
        return sibling;
      }
      current = std::move(sibling);
    }
  }
  return nullptr;
}

UiaElement FindDescendant(const UiaElement& root,
                          const ElementCondition& condition,
                          IUIAutomationCacheRequest* request) {
  UiaElement found;
  if (!root ||
      FAILED(request ? root->FindFirstBuildCache(TreeScope_Subtree,
                                                 condition.Get(), request,
                                                 found.ReleaseAndGetAddressOf())
                     : root->FindFirst(TreeScope_Subtree, condition.Get(),
                                       found.ReleaseAndGetAddressOf()))) {
    return nullptr;
  }
  return found;
}

std::vector<UiaElement> FindAll(const UiaElement& root,
                                TreeScope scope,
                                const ElementCondition& condition,
                                IUIAutomationCacheRequest* request) {
  std::vector<UiaElement> found;
  ComPtr<IUIAutomationElementArray> elements;
  int length = 0;
  if (!root ||
      FAILED(request
                 ? root->FindAllBuildCache(scope, condition.Get(), request,
                                           elements.ReleaseAndGetAddressOf())
                 : root->FindAll(scope, condition.Get(),
                                 elements.ReleaseAndGetAddressOf())) ||
      !elements || FAILED(elements->get_Length(&length))) {
    return found;
  }
  for (int i = 0; i < length; ++i) {
    UiaElement element;
    if (SUCCEEDED(elements->GetElement(i, element.ReleaseAndGetAddressOf())) &&
        element) {
      found.push_back(std::move(element));
    }
  }
  return found;
}

UiaElement FindShallowDescendant(
    IUIAutomationTreeWalker* walker,
    const UiaElement& root,
    std::initializer_list<std::wstring_view> classes,
    int max_visited) {
  if (!root) {
    return nullptr;
  }

  constexpr int kMaxDepth = 12;
  int visited = 0;
  std::vector<UiaElement> level = GetChildren(walker, root);
  for (int depth = 1; !level.empty(); ++depth) {
    std::vector<UiaElement> next_level;
    for (const UiaElement& element : level) {
      if (++visited > max_visited) {
        return nullptr;
      }
      const auto class_name = GetElementClass(element);
      if (!class_name) {
        continue;
      }
      if (std::ranges::contains(classes, *class_name)) {
        return element;
      }
      if (depth < kMaxDepth && !IsContentBoundary(element, *class_name)) {
        next_level.append_range(GetChildren(walker, element));
      }
    }
    level = std::move(next_level);
  }
  return nullptr;
}
