# chrome_plus_Next（Chrome++ 鼠标手势增强版）

[![License: GPL-3.0-only](https://img.shields.io/badge/License-GPL--3.0--only-blue.svg)](LICENSE) [![Release](https://img.shields.io/github/v/release/saresam/chrome_plus_Next?label=Release)](https://github.com/saresam/chrome_plus_Next/releases/latest) [![Build](https://github.com/saresam/chrome_plus_Next/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/saresam/chrome_plus_Next/actions/workflows/build.yml?branch=main)

> **一个 `version.dll`，把手势、轨迹与超级拖拽直接写进 Chrome 的底层。**
> 不装扩展、不开后台常驻软件、不受网页沙箱限制——普通网页、`chrome://` 系统页、新标签页、Chrome 应用商店，一划即达。

基于 [Bush2021/chrome_plus](https://github.com/Bush2021/chrome_plus)（1.21.1）深度开发的鼠标手势增强版，完整保留原版标签页、快捷键与便携化能力，并在此基础上加入**底层多段右键手势、丝滑光晕轨迹、原生级超级拖拽**。右键手势的方向识别与蓝色视觉灵感参考 [FlowMouse](https://github.com/Hmily-LCG/FlowMouse)。

---

## 🚀 为什么选它：六大核心优势

### 1️⃣ 突破扩展沙箱：系统页面也能用手势

市面上的手势扩展（如 crxMouse、Gesturefy 等）本质上是注入网页的脚本，受 Chrome 安全沙箱约束，在 `chrome://` 设置页、新标签页、Chrome 应用商店等地方**直接失效**。

本项目工作在 `version.dll` 注入的**浏览器进程消息层**，手势动作直接触发 Chrome 原生命令与滚轮消息，不依赖任何网页脚本注入。因此在扩展无法进入的页面区域，手势照样流畅响应；同时手势**刻意只在页面内容渲染窗口内触发**，不会跑到标签栏、地址栏、书签栏上乱弹菜单或误触发。

- ✅ **跨场景覆盖**：普通网页、内置设置/扩展页、新标签页、扩展商店页面，只要鼠标在页面内容区，手势就能用。
- ✅ **零脚本延迟**：直接在窗口消息钩子中识别轨迹与方向，不等网页加载、不抢页面焦点。
- ✅ **原版右键菜单不丢**：普通单击右键照常弹出 Chrome 原生菜单，只有真正划出方向才触发手势动作。

### 2️⃣ 手势不是写死的：任意方向组合 + 任意 Chrome 命令

很多底层手势补丁只做了 4 个固定方向、动作写死，配置里最多调个开关和触发距离——用着顺手算运气，不合习惯就只能将就。

在这里，**手势是由你定义的语言**：

- **多方向自由组合**：用 `L` / `R` / `U` / `D`（或直接写箭头 `←` `→` `↑` `↓`）拼接任意长度方向序列，例如 `UR`（右上）、`LUR`（左→上→右）。内置 **16 组默认手势**，覆盖网页浏览与标签管理的高频操作。
- **36 种内置动作 + 全量命令直通**：内置后退、前进、刷新、切标签、开关/恢复标签、关闭其他/所有标签、无痕窗口、全屏、缩放、查找、复制网址、查看源码等 36 个动作名；更支持 `command:ID` 直接调用 **Chrome 原生命令编号**——理论上浏览器支持的内部命令都能绑到一个手势上。
- **逐条精细控制**：`[mousegesture]` 中任意新增、覆盖或写 `none` 单独禁用某条手势；触发灵敏度 `gesture_distance` 按 DPI 自适应缩放。

### 3️⃣ 左键超级拖拽：链接和文字，一拖即开

右键手势之外，还内置了独立的**鼠标左键超级拖拽**（`super_drag`，与右键手势互不绑定）：

- **默认向右（`→`）一拖一松**：链接在当前窗口的**新标签页**打开；选中的文字用 Chrome **默认搜索引擎**在当前窗口的**新标签页**搜索（走 Chromium `? <查询词>` 命令行机制，绑定的是你的浏览器默认搜索引擎，不是写死的某一家搜索网站）。
- **不打乱网页本身**：建立在 Chrome 原生 OLE 拖放（`DoDragDrop`）流程之上，只在最终命中匹配绑定时接管结果。保留了网页原有的 `dragstart`、文字选择与普通拖放体验；选中的文字**不会在源页面被“移动删除”**。
- **懂分寸的触发边界**：没绑定的方向、按住 `Ctrl`（如复制文件/文本）、按 `Esc` 取消、拖到标签栏/书签栏/工具栏/其他程序，**一律交还 Chrome 原生行为**。
- **安全防线**：`open` 只放行 `http://` 与 `https://` 链接；选中的文字绑了 `open` 但不是 `http(s)` 地址时，自动转为默认搜索引擎搜索，绝不会拿选中文本去执行 `javascript:` 或本地程序路径。
- **自由扩展**：在 `[superdrag]` 中按 `link_<方向>`、`text_<方向>` 绑定 `open` / `search` / `none`，链接与文字的动作分开管理。

### 4️⃣ 轨迹不止是“画条线”：滤波、平滑与性能全都要

一条好看又不卡的手势轨迹，背后是一整套渲染优化：

- **1€ 滤波（One Euro Filter）**：低速精细移动时强力抑制手抖，快速划动时低延迟跟手；鼠标停顿时自动平滑追点收敛，不会拖着一条尾巴不动。
- **C1 连续中点平滑曲线**：把相邻折点转换成连续相切的中点曲线（二次贝塞尔转三次曲线绘制），转折处圆润不断折，再叠加**柔和外发光光晕、蓝色渐变与实时笔尖圆点**，配合抗锯齿绘制。
- **性能有边界**：实时合并重绘帧、只刷新脏矩形区域；轨迹点数有上限，拖得再久也不会无限吃内存；图层始终裁剪在网页区域内，松手即消失、不留残影。

### 5️⃣ 尊重原生交互：不误触、不抢按键、不打架

底层钩子写不好最容易“手势能用，但浏览器变难用了”。这里在输入状态管理上做了大量细节处理：

- **组合键互不干扰**：按住左键/中键再按右键属于组合操作，直接留给 Chrome（例如鼠标软件自带的左右键组合手势）；原生滚轮手势也不占用，标签栏滚轮切标签照常工作。
- **随时优雅取消**：手势途中按 `Esc` 或按下左/中键都会取消本次动作，且被吞下的鼠标抬起事件会成对清理、带超时兜底，**不会出现“手势取消后网页少收到一次点击”或按键卡死**。
- **全局状态干净**：鼠标捕获被其他窗口夺走、`Alt+Tab` 切出当前窗口、跨屏幕释放，都会立刻终止并清理手势与轨迹；原生 OLE 左键拖拽期间自动禁止右键手势插队。

### 6️⃣ 全源码开源 + 三架构 CI + 纯绿色便携

相比“直接丢一个编译好的 DLL 让你装”的闭源补丁，本项目把**信任与可维护性**放在第一位：

- **100% 源码公开**：全部 C++ 实现、构建脚本、测试用例与 CI 工作流都在仓库里，可审计、可修改、可自行编译，跟着上游 Chrome 版本演进不怕失联。
- **三架构持续集成**：GitHub Actions 在代码推送时自动构建 `x64`、`x86`、`arm64` 三个平台，并运行单元测试、浏览器测试与真实 Chrome 桌面交互测试（手势触发、Esc 取消、超级拖拽开标签、配置覆盖等），还额外验证 Edge、Weasel 输入法、MacType 等常见环境兼容性。
- **绿色轻量、不绑架浏览器**：只有一个 `version.dll` 注入文件，放到你的官方原版 `chrome.exe` 旁边即可生效；**不捆绑浏览器本体**，不往注册表乱写配置，Chrome 本体升级时只需替换或保留这个小文件。书签、密码、扩展等数据完全由你自己的 Chrome 决定放在哪里（也可一键启用便携目录）。

---

## 🆚 横向对比：和扩展、同类手势补丁比差在哪

| 对比维度 | 本项目（Chrome++ 手势增强版） | 传统手势扩展（crxMouse 等） | Xyy 定制版 Chrome++（同类手势补丁） |
| --- | --- | --- | --- |
| 实现层级 | `version.dll` 注入，浏览器进程鼠标钩子 | 扩展 Content Script 注入网页 | `version.dll` 注入，底层钩子 |
| `chrome://` / 新标签页 / 商店页面 | ✅ 页面内容区内可用 | ❌ 受沙箱限制失效 | ✅ 支持 |
| 手势方向与序列 | ✅ 任意多段方向组合，默认 16 组 | ✅ 多方向（受限于页面内识别） | ❌ 仅 4 个固定单方向（左/右/上/下） |
| 动作可配置性 | ✅ 36 种动作 + `command:ID` + `none` 禁用 | 有限预设动作 | ❌ 方向与动作写死，仅开关和触发距离 |
| 左键超级拖拽 | ✅ 内置链接/文字拖拽，新标签打开/搜索，方向可配 | 部分扩展提供（网页脚本模拟） | ❌ 无 |
| 轨迹绘制 | 1€ 滤波 + C1 平滑曲线 + 光晕渐变，脏矩形局部刷新 | 页面内 Canvas/SVG 绘制 | 基础蓝色轨迹线 |
| 原生交互保护 | 单击右键回放菜单、组合键让行、OLE 拖拽隔离、`Esc` 取消 | 依赖拦截 `contextmenu`，复杂场景易冲突 | 说明未提及 |
| 架构覆盖 | x64 / x86 / arm64（CI 自动产出） | 跨架构 | 公开仓库附带的 DLL 为单一 x64 架构 |
| 源码与自动化测试 | ✅ 完整源码开源，多架构 CI + 交互测试 | 视具体扩展而定 | ❌ 仓库仅提供二进制 DLL 与配置，无源码与测试 |
| 浏览器本体 | 适配你的官方 Chrome（基于 Chrome++ 1.21.1） | 适配你的 Chrome | 另提供捆绑便携 Chrome 本体的整合包（约 150 MB） |

> 说明：表中对其他项目的描述基于其公开仓库与文档（如方向数量、可配置项、是否附带源码及架构）整理；Chrome 标签栏、地址栏、书签栏等原生 UI 区域不属于网页内容窗口，本项目刻意不在这些区域触发手势或超级拖拽，以保留原生操作体验。

---

## 🖱️ 鼠标右键手势

按住鼠标右键在页面内容区滑动，划出方向序列后松开即可触发：

- **方向写法**：配置中 `L`、`R`、`U`、`D`（不区分大小写）与 `←`、`→`、`↑`、`↓` 完全等价。
- **触发距离**：默认移动超过 `gesture_distance`（默认 `20` 逻辑像素，按显示器 DPI 缩放）才算手势，轻微手抖不会误触；普通单击右键仍会弹出浏览器菜单。
- **动作匹配**：动作名不区分大小写，并忽略 `-`、`_`（如 `closeTab` 与 `close-tab` 等价）；支持 `command:XXXX` 调用 Chrome 内部命令编号（参见 [chrome_command_ids.h](https://chromium.googlesource.com/chromium/src/+/main/chrome/app/chrome_command_ids.h)）。

### 默认 16 组手势

| 方向序列 | 默认动作 | 方向序列 | 默认动作 |
| --- | --- | --- | --- |
| `←`（`L`） | 后退 | `↑↓`（`UD`） | 滚动到页面底部 |
| `→`（`R`） | 前进 | `↓↑`（`DU`） | 滚动到页面顶部 |
| `↑`（`U`） | 向上滚动 | `←→`（`LR`） | 关闭当前标签页 |
| `↓`（`D`） | 向下滚动 | `→←`（`RL`） | 重新打开刚关闭的标签页 |
| `↑←`（`UL`） | 切换到左侧或上方标签页 | `←↑`（`LU`） | 整理标签（新开空白页并关掉其余标签，不关窗口） |
| `↑→`（`UR`） | 切换到右侧或下方标签页 | `←↓`（`LD`） | 停止加载当前页面 |
| `→↑`（`RU`） | 新建标签页 | `↓←`（`DL`） | 重新打开刚关闭的标签页 |
| `→↓`（`RD`） | 刷新页面 | `↓→`（`DR`） | 关闭当前标签页 |

> 💡 **习惯“左恢复 / 右关闭 / 上滚顶 / 下滚底”这类极简四方向？**
> 不用换别的补丁，在 `chrome++.ini` 里写下面几行就能立刻拥有（想保留前进后退可改用其他方向，例如 `UL` / `UR`）：
>
> ```ini
> [mousegesture]
> ; 左滑恢复刚关闭的标签页（覆盖原 L=back）
> L=restoreTab
> ; 右滑关闭当前标签页（覆盖原 R=forward）
> R=closeTab
> ; 上滑滚到顶部、下滑滚到底部（覆盖原 U/D）
> U=scrollToTop
> D=scrollToBottom
> ; 不习惯的话把某行改为 none 或删掉即可恢复默认
> ```

在 `[mousegesture]` 节中的自定义格式为 `手势=动作`（覆盖同方向默认绑定）或 `手势=none`（移除该方向默认手势）：

```ini
[mousegesture]
; 向左下（LD）划动后松开，打开新窗口
LD=newWindow
; 向上再向右（UR）划动，执行“关闭其他标签页”（命令 ID 35023）
UR=command:35023
; 禁用默认的“右键前进”手势
R=none
```

**支持的 36 种内置动作名**（另加 `none`）：

| 分类 | 动作名 |
| --- | --- |
| 导航与页面 | `back`、`forward`、`refresh`、`stopLoading`、`scrollUp`、`scrollDown`、`scrollToTop`、`scrollToBottom` |
| 标签页 | `switchLeftTab`、`switchRightTab`、`switchFirstTab`、`switchLastTab`、`newTab`、`closeTab`、`restoreTab`、`closeAllTabs`、`closeOtherTabs`、`duplicateTab`、`copyUrl` |
| 窗口与视图 | `newWindow`、`newIncognito`、`closeWindow`、`toggleFullscreen`、`minimizeWindow`、`maximizeWindow`、`restoreWindow`、`printPage`、`find`、`zoomIn`、`zoomOut`、`resetZoom` |
| 浏览器界面 | `openHistory`、`openDownloads`、`openOptions`、`openExtensions`、`viewPageSource` |

此外还有 `none`（不执行任何动作，用于占位或禁用默认项）和 `command:ID`（执行指定编号的 Chrome 内部命令）。

> 原生细节说明：`closeTab` 遵循原版 `keep_last_tab` 设置（开启时关闭最后一个标签会改为打开新标签页而不关窗口）；`closeAllTabs` 的实现是“新开一个标签页并关闭其余标签”，用来快速清空当前窗口杂乱的标签而不关闭窗口。

---

## 🖱️ 超级拖拽（左键）

用鼠标**左键**按住链接或选中的文字，划出方向序列后在**当前窗口的网页内容区**松开：

- **默认绑定**：链接 `→`（`link_R=open`）在当前窗口新标签页打开；选中文字 `→`（`text_R=search`）用默认搜索引擎在当前窗口新标签页搜索。
- **选中文本的智能处理**：当方向绑定了 `open` 时，如果选中的文字是合法的 `http(s)` 地址就直接打开，否则自动改为用默认搜索引擎搜索这段文字。
- **原生拖放让行的场景**：方向未绑定、按住 `Ctrl`、按 `Esc` 取消、鼠标松开位置不在当前窗口网页区内（含拖到其他程序、桌面、标签栏等），或者 `super_drag=0`。

在 `chrome++.ini` 的 `[superdrag]` 节自定义，键名为 `link_<方向>` 或 `text_<方向>`：

| 动作值 | 含义 |
| --- | --- |
| `open`（或 `openLink` / `openTab` / `openInNewTab`） | 在新标签页打开链接；选中文本非 `http(s)` URL 时自动改为搜索该文本 |
| `search`（或 `searchTab` / `searchInNewTab`） | 用 Chrome 默认搜索引擎在新标签页搜索链接地址或选中的文字 |
| `none` | 关闭这一方向绑定，交还原生拖放 |

默认配置与扩展示例：

```ini
[superdrag]
; 链接向右拖 → 新标签页打开（默认）
link_R=open
; 选中文字向右拖 → 新标签页用默认搜索引擎搜索（默认）
text_R=search
; 按需添加更多方向：
; 链接向上拖 → 新标签页打开
; link_U=open
; 选中文字向下拖 → 是 http(s) URL 就打开，否则用默认搜索引擎搜索
; text_D=open
; 单独禁用链接向右拖超级拖拽
; link_R=none
```

> 兼容说明：旧配置值 `openInNewWindow` / `searchInNewWindow` 仍能识别，但行为已统一为在当前窗口的**新标签页**中打开，不再新建浏览器窗口。链接仅支持 `http://` 和 `https://`（长度与安全字符有白名单校验）。

---

## 🍃 完整保留原版 Chrome++ 能力

鼠标手势之外，原版 [chrome_plus](https://github.com/Bush2021/chrome_plus) 1.21.1 的看家本领全部保留，与手势互不冲突：

### 标签页与书签

- 双击左键关闭标签页（`double_click_close`）；右键关闭标签页（`right_click_close`，按住 `Shift` 弹出原菜单）。
- 保留最后一个标签页不被关闭（`keep_last_tab`）。
- 鼠标在标签栏滚轮切换标签页（`wheel_tab`）；鼠标悬停标签延迟激活（`hover_tab`、`hover_tab_delay`）。
- 地址栏输入或书签在新标签页打开（`open_url_new_tab`、`open_bookmark_new_tab`，支持前台 `1` / 后台 `2`），可用 `new_tab_disable`、`new_tab_disable_name` 排除新标签页本身。

### 快捷键与按键映射

- 老板键 `boss_key`：一键隐藏/恢复所有 Chrome 窗口（隐藏时自动静音音频会话，恢复时还原）。
- 网页翻译快捷键 `translate_key`：触发 Chrome 内置网页翻译（命令 `IDC_SHOW_TRANSLATE`）。
- `[keymapping]`：把任意键盘组合映射为其他按键组合或 Chrome 命令编号（如 `F2=Ctrl+PageUp` 切换左侧标签、`Alt+Shift+S=command:40015` 打开设置）。

### 便携化与启动行为

- **便携目录**：`data_dir`、`cache_dir` 指定用户数据与缓存目录（支持 `%app%` 表示 `chrome.exe` 所在目录及 `%appdata%` 等环境变量；写 `none` 使用 Chrome 默认系统路径）。
- `command_line`：追加 Chromium 启动参数（如禁用特定实验特性）。
- `launch_on_startup` / `launch_on_exit`：随浏览器启动或完全退出时执行外部程序/脚本（多条命令以 `;` 分隔）。

### 环境控制与维护

- `ignore_policies`：忽略注册表中的企业策略限制。
- `win32k`：仅在 Chrome++ 与系统环境冲突导致启动崩溃时尝试开启 win32k 支持（不建议与 MacType 同时使用）。
- `suppress_false_upgrade_notification`：隐藏便携 Chrome 误报的“浏览器版本过旧/需要重新启动”提示。
- `managed_updates`：配合外部更新工具（如 [Pitstop](https://github.com/Bush2021/pitstop)）在下载完成后应用新版本。
- `debug_log`：在 `chrome.exe` 旁生成 `Chrome++_Debug.log` 诊断日志，方便排查手势与配置问题。

---

## 📥 下载与安装

### 1. 下载版本（推荐正式版 Release，无需登录 GitHub）

**方式一：下载正式版 Release（推荐）**

进入 [Releases 发布页](https://github.com/saresam/chrome_plus_Next/releases/latest) 下载对应架构的压缩包（当前最新正式版：**[1.21.1-gesture.1](https://github.com/saresam/chrome_plus_Next/releases/tag/1.21.1-gesture.1)**，包含完整的版本号标识，开箱即用）：

| 压缩包 | 适用 Chrome 位数 |
| --- | --- |
| `chrome_plus_Next-1.21.1-gesture.1-x64.zip` | 64 位 Chrome（**绝大多数 Windows 电脑选这个**） |
| `chrome_plus_Next-1.21.1-gesture.1-x86.zip` | 32 位 Chrome |
| `chrome_plus_Next-1.21.1-gesture.1-arm64.zip` | ARM64 设备（如骁龙本） |

每个压缩包内已包含 `version.dll`、默认配置模板 `chrome++.ini`、`LICENSE.txt` 与 `THIRD_PARTY_NOTICES.txt`；Release 页面另附 `SHA256SUMS.txt` 供校验文件完整性。

**方式二：下载最新 CI 自动构建产物**

如果需要未打标签的最新代码，可进入 [GitHub Actions → Build](https://github.com/saresam/chrome_plus_Next/actions/workflows/build.yml?branch=main)，选择最新一次绿色成功的运行，在页面底部 **Artifacts** 下载（文件名形如 `version-x64-alpha-...`）。注意：GitHub 规定下载 Actions Artifacts **必须登录 GitHub 账号**（Releases 附件则不需要登录），且 Actions 版本嵌入的默认版本号形如 `alpha-提交哈希`。

不确定自己的 Chrome 架构？打开 `chrome://settings/help` 页面，版本号后面会标注 `（64 位）` / `（32 位）`；ARM 设备选 `arm64`。上游原版安装包可在 [Bush2021/chrome_plus Releases](https://github.com/Bush2021/chrome_plus/releases) 查看。

### 2. 放到 `chrome.exe` 旁边

> **强烈建议使用官方离线安装包解压出来的“纯净目录版 / 便携版”Chrome**（避免系统自动更新替换目录），不要用正在被系统更新服务占用的默认安装目录做实验。

1. 确认 Chrome 位数，下载对应架构的压缩包并解压，取出 `version.dll`。
2. 把 `version.dll` 复制到 `chrome.exe` 所在目录（例如 `Chrome\Application\` 下）。`chrome++.ini` 可选：不放则使用内置默认配置（手势和超级拖拽默认开启），需要自定义时把 [`src/chrome++.ini`](src/chrome++.ini) 复制到同一目录。
3. 启动 `chrome.exe` 即可生效。

默认路径下的目录结构示例：

```text
Chrome/
├─ Application/
│  ├─ chrome.exe
│  ├─ version.dll        # 放进去即生效
│  └─ chrome++.ini       # 可选：自定义配置文件
├─ Data/                 # 默认用户数据目录（chrome.exe 上一级目录下）
└─ Cache/                # 默认缓存目录
```

**如果 `version.dll` 没有被 Chrome 加载**（部分系统目录权限限制），可使用 [setdll](https://github.com/Bush2021/setdll/) 工具辅助加载；也可以用 [Pitstop](https://github.com/Bush2021/pitstop) 图形化管理便携 Chrome 与 Chrome++，或用 [chrome_installer](https://github.com/Bush2021/chrome_installer) 获取干净的 Chrome 文件目录。

> **编辑 `chrome++.ini` 的两条铁律**：
> 1. **编码必须是 UTF-16LE（带 BOM）**。用记事本编辑后选择“另存为”，编码选 **Unicode**（即 UTF-16 LE 带 BOM），不要用 UTF-8 直接覆盖。
> 2. **注释必须单独成行且以 `;` 开头**。Windows INI 解析器不支持行尾 `;` 注释——写在配置值后面的文字会被当成配置值的一部分导致解析失败！

---

## ⚙️ 配置速查

完整配置模板及详细中英注释见 [`src/chrome++.ini`](src/chrome++.ini)。留空或缺省某配置项时使用内置默认值；布尔开关一般为 `1` 开、`0` 关。

### `[general]` 常用项

| 配置项 | 默认值 | 说明 |
| --- | --- | --- |
| `mouse_gesture` | `1` | 启用鼠标右键手势（独立于超级拖拽） |
| `gesture_distance` | `20` | 右键开始识别手势的最小位移（96 DPI 逻辑像素，`5`–`200`，超范围取 `20`） |
| `super_drag` | `1` | 启用左键超级拖拽（即使 `mouse_gesture=0` 也可单独开启） |
| `boss_key` | 空 | 老板键组合键，例如 `Ctrl+Alt+B` |
| `translate_key` | 空 | 网页翻译快捷键，例如 `Alt+T` |
| `data_dir` / `cache_dir` | `%app%\..\Data` / `%app%\..\Cache` | 用户数据 / 缓存目录；写 `none` 则使用 Chrome 默认路径 |
| `command_line` | 空 | 追加给 Chrome 的启动参数（例如 `--disable-features=...`） |
| `launch_on_startup` / `launch_on_exit` | 空 | 启动 / 退出时执行的命令（多条用 `;` 分隔） |
| `debug_log` | `0` | 开启后生成 `Chrome++_Debug.log` |

### `[tabs]` 常用项

| 配置项 | 默认值 | 说明 |
| --- | --- | --- |
| `double_click_close` | `1` | 双击标签页关闭 |
| `right_click_close` | `0` | 右键关闭标签页（按住 `Shift` 显示原菜单） |
| `keep_last_tab` | `1` | 最后一个标签页关闭时不关闭窗口 |
| `wheel_tab` | `1` | 在标签栏滚动滚轮切换标签页 |
| `open_url_new_tab` / `open_bookmark_new_tab` | `0` | 地址栏输入 / 书签在新标签页打开（`1` 前台，`2` 后台） |
| `new_tab_disable` | `1` | 当前已在新标签页时，忽略上面两项“新标签打开”设置 |
| `hover_tab` / `hover_tab_delay` | `0` / `400` | 悬停标签激活（延迟毫秒数 `0`–`5000`，默认 400ms） |

---

## 🛠️ 从源码构建

环境要求（Windows）：

- Visual Studio 2022（含“使用 C++ 的桌面开发”工作负载）或 Build Tools
- LLVM（`clang-cl` 与 `lld`，默认工具链使用 clang-cl，也支持 Visual Studio 生成器）
- CMake（>= 3.29）与 Ninja
- 首次克隆需拉取子模块：`git submodule update --init --recursive`（包含 `detours` 与 `googletest`）

使用仓库自带的 `build.cmd`（参数顺序无关，按需传入关键字即可）：

```bat
:: 默认：ninja x64 release
.\build.cmd

:: 指定架构与配置
.\build.cmd x86 release
.\build.cmd arm64 release
.\build.cmd vs x64 debug

:: 编译测试（加 norun 只编译不运行）
.\build.cmd x64 test
.\build.cmd x64 test norun

:: 指定写入 DLL 的版本号
.\build.cmd x64 release version=1.21.1
```

完整参数格式：`build [ninja|vs] [x86|x64|arm64] [debug|release] [test [norun]] [version=VALUE]`。编译完成后产物位于 `out/<架构>/<release|debug>/`。

CI 流水线对 `x86`、`x64`、`arm64` 三架构执行编译、测试编译与自动化测试，测试矩阵覆盖单元测试、真实 Chrome 桌面交互测试，以及 Edge、Weasel、MacType 等第三方程序兼容测试。

---

## 📌 适用范围与注意事项

- **适用平台**：Windows 桌面版 Google Chrome（正式版为主，欢迎反馈 Beta / Dev / Canary 兼容问题）；其他 Chromium 内核浏览器（如 Edge）可参考兼容性测试，但不作保证。
- **手势区域**：右键手势与超级拖拽都在网页内容渲染窗口（`Chrome_RenderWidgetHostHWND`）内工作；在标签栏、地址栏、书签栏、原生右键菜单和窗口标题栏上不触发。
- **超级拖拽落点**：松开鼠标时光标必须位于**当前窗口**的网页内容区且方向命中绑定，才会执行打开/搜索；拖到其他窗口或其他程序则保持原生拖放行为。
- **问题反馈**：遇到异常可在 `chrome++.ini` 中设 `debug_log=1` 复现，附上 `chrome.exe` 旁的 `Chrome++_Debug.log`（分享前请清除隐私路径信息），并按 [CONTRIBUTING.md](CONTRIBUTING.md) 说明最小复现步骤。

---

## ❤️ 许可证与致谢

- **许可证**：[GPL-3.0-only](LICENSE)。第三方代码声明见 [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt)。
- **上游项目**：[Bush2021/chrome_plus](https://github.com/Bush2021/chrome_plus) 及所有[贡献者](https://github.com/Bush2021/chrome_plus/graphs/contributors)。
- **手势灵感**：右键手势的方向识别模型、默认方向搭配与蓝色轨迹视觉参考 [Hmily-LCG/FlowMouse](https://github.com/Hmily-LCG/FlowMouse)。
- **原始作者**：[Shuax](https://github.com/shuax/)（Chrome++ 原作者）；早期修订代码来源见 [ru-board 帖子](https://forum.ru-board.com/topic.cgi?forum=5&topic=51073&start=620&limit=1&m=1#1)。
- **其他贡献与工具链**：[面向大海](https://github.com/mxdh/)、[Ho Cheung](https://github.com/gz83/)、[Microsoft Detours](https://github.com/microsoft/Detours)。
