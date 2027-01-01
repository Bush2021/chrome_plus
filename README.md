# Chrome++ Next（鼠标手势增强分支）

[![License: GPL-3.0-only](https://img.shields.io/badge/License-GPL--3.0--only-blue.svg)](LICENSE) [![Build](https://github.com/saresam/chrome_plus/actions/workflows/build.yml/badge.svg?branch=mouse-gesture-1.21.1)](https://github.com/saresam/chrome_plus/actions/workflows/build.yml?query=branch%3Amouse-gesture-1.21.1)

基于 [Bush2021/chrome_plus](https://github.com/Bush2021/chrome_plus)（1.21.1）开发的鼠标增强分支，当前功能在分支 `mouse-gesture-1.21.1` 上维护。

这是一个通过 `version.dll` 注入 Google Chrome 的增强项目：不需要安装扩展，也不需要常驻外部程序，把 `version.dll` 放到 `chrome.exe` 同目录即可生效。它在原生浏览器行为上叠加标签页、快捷键、便携化与鼠标手势能力，解决扩展难以覆盖、外部工具不好实现的需求。右键手势的识别模型、默认绑定与蓝色轨迹参考了浏览器扩展 [FlowMouse](https://github.com/Hmily-LCG/FlowMouse)。

## 相对原版的新增特性

- **鼠标右键手势**：在网页区域按住右键滑动触发方向序列，内置 16 组手势，支持自定义动作名、`command:命令ID` 或 `none` 禁用，支持调整触发距离 `gesture_distance`，`Esc` 可取消，普通单击右键仍弹出原菜单。
- **更圆滑的手势轨迹**：使用 1€ 滤波（One Euro Filter）消除手抖、停顿后自动追点收敛，采用 C1 连续的中点平滑曲线（二次贝塞尔曲线转三次曲线绘制），带柔和光晕与蓝色渐变，并裁剪在页面区域；实时合并重绘帧、只刷新脏矩形，长轨迹点数有上限，不随拖动时长无限增长。
- **超级拖拽**：用左键拖拽网页里的链接或选中文字并划出方向序列（默认 `→`）后松开，链接在当前窗口的**新标签页**打开、选中文字使用 Chrome **默认搜索引擎**在当前窗口的**新标签页**搜索。支持在 `[superdrag]` 中自定义方向与动作。
- **更稳的输入与状态管理**：修复右键手势中左/中键按下导致吞放标志残留的问题；在原生 OLE 拖拽期间不触发右键手势；跨窗口释放或失去捕获时正确清理手势状态与轨迹。

## 原有功能一览

### 标签页与书签

- 双击左键关闭标签页；右键关闭标签页（按住 `Shift` 弹出原菜单）。
- 保留最后一个标签页不被关闭（`keep_last_tab`）。
- 鼠标在标签栏滚轮切换标签页（`wheel_tab`）；鼠标停留在标签上延迟激活（`hover_tab`、`hover_tab_delay`）。
- 地址栏输入或书签在新标签页打开（`open_url_new_tab`、`open_bookmark_new_tab`），可用 `new_tab_disable`、`new_tab_disable_name` 排除新标签页。

### 快捷键与按键映射

- 老板键 `boss_key`：一键隐藏/恢复所有 Chrome 窗口，可配合静音。
- 网页翻译快捷键 `translate_key`。
- `[keymapping]`：把指定按键映射为其他按键组合或 Chrome 命令 ID（如 `Alt+Shift+S=command:40015`）。

### 便携化与启动行为

- `data_dir`、`cache_dir` 指定用户数据与缓存目录，默认跟随程序目录便携运行。
- `command_line` 追加 Chromium 启动参数。
- `launch_on_startup`、`launch_on_exit` 随浏览器启动或退出执行程序/脚本。

### 环境控制

- `ignore_policies`：忽略注册表中的企业策略。
- `win32k`：仅在 Chrome++ 导致启动崩溃时尝试启用 win32k 支持（不建议与 MacType 同时使用）。
- `suppress_false_upgrade_notification`：隐藏便携 Chrome 误报的“版本已过期”提示。
- `managed_updates`：配合外部更新工具（如 [Pitstop](https://github.com/Bush2021/pitstop)）应用已下载的新版本。
- `debug_log`：在 `chrome.exe` 旁生成 `Chrome++_Debug.log` 诊断日志。

## 支持与下载

- 支持目标：Windows 下的 Google Chrome 正式版为主，也欢迎反馈 Beta、Dev、Canary 的兼容问题；其他 Chromium 内核浏览器不作保证。
- 本分支暂无单独的 Releases 安装包，可通过以下方式获取：
  - 在本仓库的 [Actions → Build](https://github.com/saresam/chrome_plus/actions/workflows/build.yml?query=branch%3Amouse-gesture-1.21.1) 运行详情页下载构建产物 `version-x64`、`version-x86` 或 `version-arm64`（与 Chrome 位数一致）。
  - 按下方“从源码构建”自行编译，编译产物在 `out/<架构>/release/` 下。
- 原版上游发布页：[Bush2021/chrome_plus Releases](https://github.com/Bush2021/chrome_plus/releases)。

## 安装

最简单的手动安装方式：

1. 确认 Chrome 的位数（32 位、64 位或 ARM64），下载对应架构的构建产物。
2. 将 `version.dll` 和 `chrome++.ini` 复制到 `chrome.exe` 所在目录。
3. 按需要编辑 `chrome++.ini`（UTF-16LE 编码的 INI 文件，保持编码保存），重启 Chrome 生效。

目录结构示例：

```text
Chrome/
├─ chrome.exe
├─ version.dll        # Chrome++ 本体（与 Chrome 架构一致）
├─ chrome++.ini       # 配置文件（可选，缺省时使用内置默认配置）
├─ Data/              # 默认用户数据目录（可在 ini 中修改）
└─ Cache/             # 默认缓存目录
```

其他方式：

- 图形化管理：使用 [Pitstop](https://github.com/Bush2021/pitstop) 管理便携 Chrome 与 Chrome++。
- 纯净程序文件：可使用 [Chrome 离线安装包工具](https://github.com/Bush2021/chrome_installer) 解压两次后取目录内文件。
- 若 `version.dll` 未被系统加载，可尝试 [setdll](https://github.com/Bush2021/setdll/)。

> 建议面向不带自动更新组件的便携版 Chrome 部署；系统安装版 Chrome 受更新与环境因素影响较大。

## 配置说明

完整配置模板与注释见 [`src/chrome++.ini`](src/chrome++.ini)，所有值都在该文件内修改。若某项留空或不存在，则使用默认值；函数开关一般 `0` 表示关闭、`1` 表示开启。注释须单独成行并以 `;` 开头（不要写在配置值后面）；模板为 UTF-16LE（带 BOM）编码，用记事本编辑请保存为“Unicode”编码。

### `[general]` 常用项

| 配置项 | 默认值 | 说明 |
| --- | --- | --- |
| `mouse_gesture` | `1` | 启用网页区域的鼠标右键手势 |
| `gesture_distance` | `20` | 右键触发手势所需的最小位移（逻辑像素，范围 `5-200`，超出取默认 20） |
| `super_drag` | `1` | 启用鼠标左键超级拖拽（独立于右键手势开关） |
| `boss_key` | 空 | 老板键组合，如 `Ctrl+Alt+B` |
| `translate_key` | 空 | 翻译当前网页的快捷键 |
| `data_dir` / `cache_dir` | `..\Data` / `..\Cache` | 用户数据/缓存目录；写 `none` 表示用 Chrome 默认路径 |
| `command_line` | 空 | 追加给 Chrome 的启动参数 |
| `launch_on_startup` / `launch_on_exit` | 空 | 启动/退出时执行的命令 |
| `debug_log` | `0` | 输出 `Chrome++_Debug.log` 日志 |

### `[tabs]` 常用项

| 配置项 | 默认值 | 说明 |
| --- | --- | --- |
| `double_click_close` | `1` | 双击标签页关闭 |
| `right_click_close` | `0` | 右键关闭标签页（按住 Shift 显示原菜单） |
| `keep_last_tab` | `1` | 最后一个标签页关闭时不关闭窗口 |
| `wheel_tab` | `1` | 在标签栏滚动鼠标滚轮切换标签页 |
| `open_url_new_tab` / `open_bookmark_new_tab` | `0` | 地址栏输入 / 书签在新标签打开（`1` 前台，`2` 后台） |
| `hover_tab` / `hover_tab_delay` | `0` / `400` | 悬停激活标签及延迟毫秒数（0–5000） |

## 鼠标右键手势

按住鼠标右键在网页内容区域滑动，划出方向序列后松开：

- 方向写作 `L`（←）、`R`（→）、`U`（↑）、`D`（↓），配置和动作用方向符号 `← → ↑ ↓` 同样有效。
- 超过 `gesture_distance` 才开始识别并绘制轨迹；单击右键仍会弹出浏览器菜单。
- 右键手势途中按下左键或中键会取消该次手势；按 `Esc` 也可取消；普通单击右键仍会打开原生右键菜单。
- 内置动作名为 `scrollUp`、`scrollDown`、`scrollToTop`、`scrollToBottom`、`back`、`forward`、`newTab`、`closeTab`、`restoreTab` 等；动作名不区分大小写并忽略 `-`、`_`，也支持直接指定 Chrome 命令编号 `key=command:XXXX`（参见 [chrome_command_ids.h](https://chromium.googlesource.com/chromium/src/+/main/chrome/app/chrome_command_ids.h)）。

默认绑定如下（方向 `←` 对应左，`→` 对应右，`↑` 对应上，`↓` 对应下）：

| 方向序列 | 默认动作 | 方向序列 | 默认动作 |
| --- | --- | --- | --- |
| `←` | 后退 | `↑↓` | 滚动到页面底部 |
| `→` | 前进 | `↓↑` | 滚动到页面顶部 |
| `↑` | 向上滚动 | `←→` | 关闭当前标签页 |
| `↓` | 向下滚动 | `→←` | 重新打开刚关闭的标签页 |
| `↑←` | 切换到左侧或上方的标签页 | `←↑` | 关闭所有标签页 |
| `↑→` | 切换到右侧或下方的标签页 | `←↓` | 停止加载当前页面 |
| `→↑` | 新建标签页 | `↓←` | 重新打开刚关闭的标签页 |
| `→↓` | 刷新页面 | `↓→` | 关闭当前标签页 |

在 `chrome++.ini` 的 `[mousegesture]` 节自定义（`手势=动作`、`手势=command:命令ID`、`手势=none`）：

```ini
[mousegesture]
; 向左下（LD）划动后松开，打开新窗口
LD=newWindow
; 向上再向右（UR）划动，执行“关闭其他标签页”（命令 ID 35023）
UR=command:35023
; 禁用内置的“右键前进”手势
R=none
```

支持的常用动作名：`none`、`back`、`forward`、`refresh`、`stopLoading`、`scrollUp`、`scrollDown`、`scrollToTop`、`scrollToBottom`、`switchLeftTab`、`switchRightTab`、`switchFirstTab`、`switchLastTab`、`newTab`、`closeTab`、`restoreTab`、`closeAllTabs`、`closeOtherTabs`、`newWindow`、`newIncognito`、`closeWindow`、`duplicateTab`、`toggleFullscreen`、`minimizeWindow`、`maximizeWindow`、`restoreWindow`、`printPage`、`find`、`zoomIn`、`zoomOut`、`resetZoom`、`openHistory`、`openDownloads`、`openOptions`、`openExtensions`、`copyUrl`、`viewPageSource`。

## 超级拖拽

用鼠标**左键**按住链接或选中的文字拖动：

- 默认向右（`→`）划出并松开：链接在当前窗口的**新标签页**打开；选中文字用 Chrome **默认搜索引擎**在当前窗口的**新标签页**搜索（走 Chromium 的 `? <查询词>` 命令行机制，不绑定特定搜索引擎）。
- 选中内容被拖动后不会在源页面被“移动删除”，原标签仍停留在原页面。
- **保持原生拖放的情况**：手势方向未绑定（如默认向左/上/下）、按住 `Ctrl`（如复制）、按 `Esc` 取消、松开鼠标时光标位于标签栏/书签栏/工具栏等非网页区域，或总开关 `super_drag=0`。
- **链接安全限制**：`open` 只打开 `http://` 和 `https://` 链接；选中文字绑了 `open` 但不是 `http(s)` URL 时，自动改为用默认搜索引擎搜索这段文字。

在 `chrome++.ini` 的 `[superdrag]` 节自定义，键名为 `link_<方向>`（针对链接）或 `text_<方向>`（针对选中的文字）：

| 动作值 | 含义 |
| --- | --- |
| `open`（或 `openLink` / `openTab` / `openInNewTab`，兼容旧值 `openInNewWindow`） | 在新标签页打开链接；选中文本非 URL 时搜索该文本 |
| `search`（或 `searchTab` / `searchInNewTab`，兼容旧值 `searchInNewWindow`） | 用默认搜索引擎在新标签页搜索链接地址或选中的文字 |
| `none` | 关闭这一默认或已有绑定，走原生拖放 |

默认配置与示例：

```ini
[superdrag]
; 链接向右拖 → 新标签页打开（默认）
link_R=open
; 选中文字向右拖 → 新标签页用默认搜索引擎搜索（默认）
text_R=search
; 按需取消注释开启更多方向：
; 链接向上拖 → 新标签页打开
; link_U=open
; 选中文字向下拖 → 是 http(s) URL 就打开，否则用默认搜索引擎搜索
; text_D=open
; 禁用链接向右拖超级拖拽
; link_R=none
```

超级拖拽的运行建立在 Chrome 自身的原生 OLE 拖放流程之上，只在最终命中时接管结果，因此保留了网页的 `dragstart`、文字选择和正常拖放体验。

## 从源码构建

环境要求（Windows）：

- Visual Studio 2022（含“使用 C++ 的桌面开发”工作负载）或 Build Tools
- LLVM（`clang-cl` 与 `lld`，默认工具链使用 clang-cl，也支持 `vs` 生成器）
- CMake（>= 3.29）与 Ninja
- 首次克隆需拉取子模块：`git submodule update --init --recursive`

使用仓库自带的 `build.cmd`：

```bat
:: 默认：ninja x64 release
.\build.cmd

:: 指定架构 / 配置
.\build.cmd x86 release
.\build.cmd arm64 release
.\build.cmd vs x86 debug

:: 编译并运行测试（加 norun 只编译不运行）
.\build.cmd x64 test
.\build.cmd x64 test norun

:: 指定版本号
.\build.cmd x64 release version=1.21.1
```

完整参数：`build [ninja|vs] [x86|x64|arm64] [debug|release] [test [norun]] [version=VALUE]`。

CI 会对 x86、x64、arm64 三种架构执行编译、单元测试、浏览器测试与桌面交互测试，并检查 Edge、Weasel、MacType 等外部程序兼容性。

## 支持范围与已知限制

- 只针对桌面版 Windows 的 Google Chrome 设计，不面向扩展插件 API 或其他平台。
- 右键手势与超级拖拽只在网页内容区域（`Chrome_RenderWidgetHostHWND`）内生效；在标签栏、地址栏、书签栏等区域不会触发手势轨迹或超级拖拽。
- 超级拖拽只在松开时光标仍位于当前窗口的网页内容区且手势绑定匹配时接管；拖到其他窗口、其他程序、标签栏、书签栏或工具栏时均保持 Chrome 原生拖放行为。
- 开启 `debug_log=1` 后遇到问题，请附上 `Chrome++_Debug.log`（分享前注意清除路径等隐私内容），并按 [CONTRIBUTING.md](CONTRIBUTING.md) 提供最小复现步骤。

## 许可证与致谢

- 许可证：[GPL-3.0-only](LICENSE)。第三方代码声明见 [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt)。
- 上游项目：[Bush2021/chrome_plus](https://github.com/Bush2021/chrome_plus) 及所有[贡献者](https://github.com/Bush2021/chrome_plus/graphs/contributors)。
- 手势识别模型、默认方向绑定与蓝色轨迹视觉参考：[Hmily-LCG/FlowMouse](https://github.com/Hmily-LCG/FlowMouse)。
- 原始作者：[Shuax](https://github.com/shuax/)（Chrome++ 原作者）；初版修订代码来源见 [ru-board 帖子](https://forum.ru-board.com/topic.cgi?forum=5&topic=51073&start=620&limit=1&m=1#1)。
- 其他贡献与工具链：[面向大海](https://github.com/mxdh/)、[Ho Cheung](https://github.com/gz83/)、[Microsoft Detours](https://github.com/microsoft/Detours)。
