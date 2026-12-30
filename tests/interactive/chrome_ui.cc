#include "chrome_ui.h"

#include <windows.h>

#include <dwmapi.h>
#include <oleauto.h>
#include <uiautomation.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace {

template <typename T>
class Com {
 public:
  Com() = default;
  Com(const Com&) = delete;
  Com& operator=(const Com&) = delete;
  ~Com() {
    if (pointer_) {
      pointer_->Release();
    }
  }
  T* operator->() const { return pointer_; }
  T** operator&() { return &pointer_; }
  T* get() const { return pointer_; }

 private:
  T* pointer_ = nullptr;
};

std::wstring Name(IUIAutomationElement* element) {
  BSTR name = nullptr;
  if (FAILED(element->get_CurrentName(&name)) || !name) {
    return {};
  }
  std::wstring result(name, SysStringLen(name));
  SysFreeString(name);
  return result;
}

std::wstring Value(IUIAutomationElement* field) {
  VARIANT value{};
  if (FAILED(
          field->GetCurrentPropertyValue(UIA_ValueValuePropertyId, &value))) {
    return {};
  }
  std::wstring text;
  if (value.vt == VT_BSTR) {
    text.assign(value.bstrVal, ::SysStringLen(value.bstrVal));
  }
  ::VariantClear(&value);
  return text;
}

bool TypeCondition(IUIAutomation* automation,
                   CONTROLTYPEID type,
                   Com<IUIAutomationCondition>& out) {
  VARIANT value;
  VariantInit(&value);
  value.vt = VT_I4;
  value.lVal = type;
  return SUCCEEDED(automation->CreatePropertyCondition(
             UIA_ControlTypePropertyId, value, &out)) &&
         out.get();
}

bool TextCondition(IUIAutomation* automation,
                   PROPERTYID property,
                   std::wstring_view text,
                   Com<IUIAutomationCondition>& out) {
  VARIANT value{};
  value.vt = VT_BSTR;
  value.bstrVal =
      ::SysAllocStringLen(text.data(), static_cast<UINT>(text.size()));
  const HRESULT created =
      automation->CreatePropertyCondition(property, value, &out);
  ::VariantClear(&value);
  return SUCCEEDED(created) && out.get();
}

bool ClassCondition(IUIAutomation* automation,
                    std::wstring_view class_name,
                    Com<IUIAutomationCondition>& out) {
  return TextCondition(automation, UIA_ClassNamePropertyId, class_name, out);
}

INPUT MouseInput(DWORD flags, LONG data = 0) {
  INPUT input{.type = INPUT_MOUSE};
  input.mi.dwFlags = flags;
  input.mi.mouseData = static_cast<DWORD>(data);
  return input;
}

void Send(std::initializer_list<INPUT> inputs) {
  ::SendInput(static_cast<UINT>(inputs.size()),
              const_cast<INPUT*>(inputs.begin()), sizeof(INPUT));
  // Lets Chrome take the input before the next, as a person's hand would.
  std::this_thread::sleep_for(50ms);
}

INPUT KeyInput(WORD vk, bool up) {
  INPUT input{.type = INPUT_KEYBOARD};
  input.ki.wVk = vk;
  input.ki.wScan = static_cast<WORD>(::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
  input.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
  switch (vk) {
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_HOME:
    case VK_END:
    case VK_INSERT:
    case VK_DELETE:
    case VK_RCONTROL:
    case VK_RMENU:
    case VK_LWIN:
    case VK_RWIN:
      input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
      break;
  }
  return input;
}

}  // namespace

ChromeUi::ChromeUi() {
  ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  ::CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                     __uuidof(IUIAutomation),
                     reinterpret_cast<void**>(&automation_));
}

ChromeUi::~ChromeUi() {
  if (automation_) {
    automation_->Release();
  }
  ::CoUninitialize();
}

HWND ChromeUi::MainWindow(DWORD pid) {
  struct Search {
    DWORD pid;
    HWND window = nullptr;
    LONG area = 0;
  } search{pid};
  ::EnumWindows(
      [](HWND hwnd, LPARAM param) -> BOOL {
        auto* search = reinterpret_cast<Search*>(param);
        DWORD owner = 0;
        ::GetWindowThreadProcessId(hwnd, &owner);
        RECT rect;
        if (owner != search->pid || !::IsWindowVisible(hwnd) ||
            ::GetWindow(hwnd, GW_OWNER) || !::GetWindowRect(hwnd, &rect)) {
          return TRUE;
        }
        const LONG area = (rect.right - rect.left) * (rect.bottom - rect.top);
        if (area > search->area) {
          search->window = hwnd;
          search->area = area;
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&search));
  return search.window;
}

std::vector<Tab> ChromeUi::Tabs(HWND window) const {
  std::vector<Tab> tabs;
  Com<IUIAutomationElement> root;
  Com<IUIAutomationCondition> condition;
  Com<IUIAutomationElementArray> found;
  if (!automation_ || FAILED(automation_->ElementFromHandle(window, &root)) ||
      !root.get() ||
      !TypeCondition(automation_, UIA_TabItemControlTypeId, condition) ||
      FAILED(root->FindAll(TreeScope_Descendants, condition.get(), &found)) ||
      !found.get()) {
    return tabs;
  }
  int count = 0;
  found->get_Length(&count);
  for (int i = 0; i < count; ++i) {
    Com<IUIAutomationElement> element;
    if (FAILED(found->GetElement(i, &element)) || !element.get()) {
      continue;
    }
    // The panels of DevTools are tab items too.
    BSTR class_name = nullptr;
    element->get_CurrentClassName(&class_name);
    const std::wstring_view name(class_name, ::SysStringLen(class_name));
    const bool is_tab = name == L"Tab" || name == L"TabView";
    ::SysFreeString(class_name);
    if (!is_tab) {
      continue;
    }
    Tab tab{.name = Name(element.get())};
    element->get_CurrentBoundingRectangle(&tab.rect);
    if (tab.rect.right <= tab.rect.left) {
      continue;
    }
    Com<IUIAutomationSelectionItemPattern> selection;
    BOOL selected = FALSE;
    if (SUCCEEDED(element->GetCurrentPatternAs(
            UIA_SelectionItemPatternId,
            __uuidof(IUIAutomationSelectionItemPattern),
            reinterpret_cast<void**>(&selection))) &&
        selection.get()) {
      selection->get_CurrentIsSelected(&selected);
    }
    tab.selected = selected;
    tabs.push_back(tab);
  }
  return tabs;
}

std::optional<Tab> ChromeUi::FindTab(HWND window,
                                     std::wstring_view name) const {
  for (const Tab& tab : Tabs(window)) {
    if (tab.name.starts_with(name)) {
      return tab;
    }
  }
  return std::nullopt;
}

std::optional<RECT> ChromeUi::Find(HWND window,
                                   CONTROLTYPEID type,
                                   std::wstring_view name) const {
  Com<IUIAutomationElement> root;
  Com<IUIAutomationCondition> condition;
  Com<IUIAutomationElementArray> found;
  if (!automation_ || FAILED(automation_->ElementFromHandle(window, &root)) ||
      !root.get() || !TypeCondition(automation_, type, condition) ||
      FAILED(root->FindAll(TreeScope_Descendants, condition.get(), &found)) ||
      !found.get()) {
    return std::nullopt;
  }
  int count = 0;
  found->get_Length(&count);
  for (int i = 0; i < count; ++i) {
    Com<IUIAutomationElement> element;
    if (SUCCEEDED(found->GetElement(i, &element)) && element.get() &&
        Name(element.get()) == name) {
      RECT rect;
      element->get_CurrentBoundingRectangle(&rect);
      return rect;
    }
  }
  return std::nullopt;
}

std::vector<RECT> ChromeUi::FindByClass(HWND window,
                                        std::wstring_view class_name) const {
  std::vector<RECT> rects;
  Com<IUIAutomationElement> root;
  Com<IUIAutomationCondition> condition;
  Com<IUIAutomationElementArray> found;
  if (!automation_ || !ClassCondition(automation_, class_name, condition) ||
      FAILED(automation_->ElementFromHandle(window, &root)) || !root.get() ||
      FAILED(root->FindAll(TreeScope_Descendants, condition.get(), &found)) ||
      !found.get()) {
    return rects;
  }
  int count = 0;
  found->get_Length(&count);
  for (int i = 0; i < count; ++i) {
    Com<IUIAutomationElement> element;
    RECT rect;
    if (SUCCEEDED(found->GetElement(i, &element)) && element.get() &&
        SUCCEEDED(element->get_CurrentBoundingRectangle(&rect))) {
      rects.push_back(rect);
    }
  }
  std::ranges::sort(rects, {}, &RECT::left);
  return rects;
}

std::optional<RECT> ChromeUi::FindById(HWND window,
                                       std::wstring_view id) const {
  Com<IUIAutomationElement> root;
  Com<IUIAutomationCondition> condition;
  Com<IUIAutomationElement> element;
  RECT rect;
  if (!automation_ ||
      !TextCondition(automation_, UIA_AutomationIdPropertyId, id, condition) ||
      FAILED(automation_->ElementFromHandle(window, &root)) || !root.get() ||
      FAILED(
          root->FindFirst(TreeScope_Descendants, condition.get(), &element)) ||
      !element.get() || FAILED(element->get_CurrentBoundingRectangle(&rect))) {
    return std::nullopt;
  }
  return rect;
}

std::wstring ChromeUi::FieldText(HWND window,
                                 std::wstring_view class_name) const {
  Com<IUIAutomationElement> root;
  Com<IUIAutomationCondition> condition;
  Com<IUIAutomationElement> field;
  if (!automation_ || !ClassCondition(automation_, class_name, condition) ||
      FAILED(automation_->ElementFromHandle(window, &root)) || !root.get() ||
      FAILED(root->FindFirst(TreeScope_Descendants, condition.get(), &field)) ||
      !field.get()) {
    return {};
  }
  return Value(field.get());
}

std::wstring ChromeUi::FocusedText() const {
  Com<IUIAutomationElement> focused;
  if (!automation_ || FAILED(automation_->GetFocusedElement(&focused)) ||
      !focused.get()) {
    return {};
  }
  return Value(focused.get());
}

std::wstring ChromeUi::FocusedName() const {
  Com<IUIAutomationElement> focused;
  if (!automation_ || FAILED(automation_->GetFocusedElement(&focused)) ||
      !focused.get()) {
    return {};
  }
  return Name(focused.get());
}

bool ChromeUi::MenuOpen(DWORD pid, HWND main) const {
  struct Search {
    DWORD pid;
    HWND main;
    std::vector<HWND> windows;
  } search{pid, main};
  ::EnumWindows(
      [](HWND hwnd, LPARAM param) -> BOOL {
        auto* search = reinterpret_cast<Search*>(param);
        DWORD owner = 0;
        ::GetWindowThreadProcessId(hwnd, &owner);
        if (owner == search->pid && hwnd != search->main &&
            ::IsWindowVisible(hwnd)) {
          search->windows.push_back(hwnd);
        }
        return TRUE;
      },
      reinterpret_cast<LPARAM>(&search));
  for (HWND window : search.windows) {
    for (CONTROLTYPEID type :
         {UIA_MenuControlTypeId, UIA_MenuItemControlTypeId}) {
      Com<IUIAutomationElement> root;
      Com<IUIAutomationCondition> condition;
      Com<IUIAutomationElement> menu;
      if (SUCCEEDED(automation_->ElementFromHandle(window, &root)) &&
          root.get() && TypeCondition(automation_, type, condition) &&
          SUCCEEDED(
              root->FindFirst(TreeScope_Subtree, condition.get(), &menu)) &&
          menu.get()) {
        return true;
      }
    }
  }
  return false;
}

std::optional<RECT> ChromeUi::FocusedRect() const {
  Com<IUIAutomationElement> focused;
  RECT rect;
  if (!automation_ || FAILED(automation_->GetFocusedElement(&focused)) ||
      !focused.get() || FAILED(focused->get_CurrentBoundingRectangle(&rect))) {
    return std::nullopt;
  }
  return rect;
}

void SaveScreenshot(const std::filesystem::path& path) {
  const int left = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
  const int top = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
  const int width = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
  const int height = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
  HDC screen = ::GetDC(nullptr);
  HDC memory = ::CreateCompatibleDC(screen);
  HBITMAP bitmap = ::CreateCompatibleBitmap(screen, width, height);
  HGDIOBJ old = ::SelectObject(memory, bitmap);
  ::BitBlt(memory, 0, 0, width, height, screen, left, top,
           SRCCOPY | CAPTUREBLT);
  ::SelectObject(memory, old);
  BITMAPINFOHEADER info{.biSize = sizeof(info),
                        .biWidth = width,
                        .biHeight = height,
                        .biPlanes = 1,
                        .biBitCount = 24,
                        .biCompression = BI_RGB};
  const DWORD stride = (width * 3 + 3) & ~3;
  std::vector<BYTE> pixels(static_cast<size_t>(stride) * height);
  ::GetDIBits(memory, bitmap, 0, height, pixels.data(),
              reinterpret_cast<BITMAPINFO*>(&info), DIB_RGB_COLORS);
  ::DeleteObject(bitmap);
  ::DeleteDC(memory);
  ::ReleaseDC(nullptr, screen);
  const DWORD offset = sizeof(BITMAPFILEHEADER) + sizeof(info);
  const BITMAPFILEHEADER header{
      .bfType = 0x4D42,
      .bfSize = offset + static_cast<DWORD>(pixels.size()),
      .bfOffBits = offset};
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char*>(&header), sizeof(header));
  file.write(reinterpret_cast<const char*>(&info), sizeof(info));
  file.write(reinterpret_cast<const char*>(pixels.data()),
             static_cast<std::streamsize>(pixels.size()));
}

std::string ForegroundWindowText() {
  HWND window = ::GetForegroundWindow();
  char name[256] = {};
  ::GetClassNameA(window, name, sizeof(name));
  DWORD pid = 0;
  ::GetWindowThreadProcessId(window, &pid);
  return std::format("{} of process {}", window ? name : "nothing", pid);
}

std::string WindowStateText(HWND window) {
  RECT rect{};
  ::GetWindowRect(window, &rect);
  BOOL cloaked = FALSE;
  ::DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
  return std::format("visible {} iconic {} cloaked {} rect {},{} {}x{}",
                     ::IsWindowVisible(window), ::IsIconic(window), cloaked,
                     rect.left, rect.top, rect.right - rect.left,
                     rect.bottom - rect.top);
}

POINT Center(const RECT& rect) {
  return {(rect.left + rect.right) / 2, (rect.top + rect.bottom) / 2};
}

namespace {

INPUT MoveInput(POINT point) {
  const int left = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
  const int top = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
  const int width = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
  const int height = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
  INPUT input = MouseInput(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE |
                           MOUSEEVENTF_VIRTUALDESK);
  input.mi.dx = MulDiv(point.x - left, 65535, width - 1);
  input.mi.dy = MulDiv(point.y - top, 65535, height - 1);
  return input;
}

}  // namespace

void MoveTo(POINT point) {
  Send({MoveInput(point)});
}

void ButtonDown(POINT point, Button button) {
  MoveTo(point);
  Send({MouseInput(static_cast<DWORD>(button))});
}

void ButtonUp(POINT point, Button button) {
  MoveTo(point);
  // Each button's flag for up is the one after its flag for down.
  Send({MouseInput(static_cast<DWORD>(button) << 1)});
}

void Click(POINT point, Button button) {
  ButtonDown(point, button);
  ButtonUp(point, button);
}

void ClickMovingTo(POINT point, POINT next) {
  ButtonDown(point);
  Send({MouseInput(MOUSEEVENTF_LEFTUP), MoveInput(next)});
}

void DoubleClick(POINT point) {
  MoveTo(point);
  Send({MouseInput(MOUSEEVENTF_LEFTDOWN), MouseInput(MOUSEEVENTF_LEFTUP),
        MouseInput(MOUSEEVENTF_LEFTDOWN), MouseInput(MOUSEEVENTF_LEFTUP)});
}

void MiddleClickAndHold(POINT point) {
  MoveTo(point);
  Send({MouseInput(MOUSEEVENTF_MIDDLEDOWN), MouseInput(MOUSEEVENTF_MIDDLEUP),
        MouseInput(MOUSEEVENTF_MIDDLEDOWN)});
}

void Wheel(POINT point, int notches) {
  TurnWheel(point, notches * WHEEL_DELTA);
}

void TurnWheel(POINT point, int delta) {
  MoveTo(point);
  Send({MouseInput(MOUSEEVENTF_WHEEL, delta)});
}

void KeyDown(WORD vk) {
  Send({KeyInput(vk, false)});
}

void KeyUp(WORD vk) {
  Send({KeyInput(vk, true)});
}

void Press(WORD vk) {
  KeyDown(vk);
  KeyUp(vk);
}

void Press(std::initializer_list<WORD> modifiers, WORD vk) {
  for (WORD modifier : modifiers) {
    KeyDown(modifier);
  }
  Press(vk);
  for (auto it = std::rbegin(modifiers); it != std::rend(modifiers); ++it) {
    KeyUp(*it);
  }
}

void Type(std::wstring_view text) {
  for (wchar_t c : text) {
    INPUT down{.type = INPUT_KEYBOARD};
    down.ki.wScan = c;
    down.ki.dwFlags = KEYEVENTF_UNICODE;
    INPUT up = down;
    up.ki.dwFlags |= KEYEVENTF_KEYUP;
    Send({down, up});
  }
}
