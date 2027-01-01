# Chrome++ Next
[![LICENSE](https://img.shields.io/badge/License-GPL--3.0--only-blue.svg?style=for-the-badge&logo=github "LICENSE")](https://github.com/Bush2021/chrome_plus/blob/main/LICENSE) [![LAST COMMIT](https://img.shields.io/github/last-commit/Bush2021/chrome_plus?color=blue&logo=github&style=for-the-badge "LAST COMMIT")](https://github.com/Bush2021/chrome_plus/commits/main) [![STARS](https://img.shields.io/github/stars/Bush2021/chrome_plus?color=brightgreen&logo=github&style=for-the-badge "STARS")](https://github.com/Bush2021/chrome_plus/stargazers) ![SIZES](https://img.shields.io/github/languages/code-size/Bush2021/chrome_plus?color=brightgreen&logo=github&style=for-the-badge "SIZES")

简体中文 | [English](README.md)

Chrome++ Next 是一个 `version.dll` 注入项目，会与 `chrome.exe` 一同加载，在浏览器启动时增强标签页、快捷键、便携化、命令行参数以及策略相关行为。

## 项目简介
- 面向 Windows 下的 Google Chrome。
- 通过将 `version.dll` 放在 `chrome.exe` 同目录的方式工作。
- 重点是对浏览器原生行为做增强，而不是做额外的界面壳层或扩展。
- 优先处理扩展难以实现、或外部方案无法很好解决的能力。

## 支持策略
- 稳定版 Google Chrome 是主要支持目标，也欢迎 Beta、Dev 和 Canary 的回归问题反馈。
- 其它 Chromium 分支浏览器能用则用，但不属于正式支持目标。
- 反馈问题和提交 PR 的方法见 [CONTRIBUTING.md](CONTRIBUTING.md)。

## 获取
- [Releases](https://github.com/Bush2021/chrome_plus/releases)

## 安装

推荐使用 [Pitstop](https://github.com/Bush2021/pitstop)，自动部署 Chrome 和 Chrome++ Next，并在图形界面中管理配置与更新。开启自动更新后，Chrome 更新也可以通过 Chrome 原生的“重新启动以更新”完成。

<details>
<summary>手动安装</summary>

- 请确保将 `version.dll` 放在 `chrome.exe` 同一目录。
- 如需 Chrome 程序文件，可使用 [Chrome 离线安装包](https://github.com/Bush2021/chrome_installer)，解压两次后直接使用解包得到的 Chrome 程序文件。
- 本项目面向便携式 Chrome 部署场景。如果系统中保留了 updater 组件或其它 Chrome 遗留项，由此产生的环境问题需要自行处理。
- 如果 `version.dll` 没有被正确加载，可以尝试 [setdll](https://github.com/Bush2021/setdll/)。

</details>

## 功能概览
### 标签页与书签行为
- 双击关闭标签页。
- 右键关闭标签页，按住 `Shift` 保留原始菜单。
- 保留最后一个标签页，避免关闭整个浏览器窗口。
- 鼠标悬停标签栏时滚轮切换标签页。
- 鼠标在标签页上停留后自动激活该标签页。
- 将地址栏输入内容或书签在新标签页中打开。
- 通过 `new_tab_disable` 和 `new_tab_disable_name` 控制新标签页判定。

### 快捷键与按键映射
- 配置老板键以隐藏和恢复 Chrome 窗口，并随之静音与恢复静音。
- 配置网页翻译快捷键。
- 通过 `keymapping` 将按键映射到其它快捷键或 Chrome 命令 ID。

### 鼠标手势
- 在网页区域按住鼠标右键并划出方向序列；只支持鼠标右键手势（没有滚轮手势或组合键手势）。内置 16 种手势及默认动作与下表一致。
- 单击右键仍会打开 Chrome 原有菜单；移动超过阈值后变为手势，并抑制该次按压的菜单；按 `Esc` 可取消手势。手势激活后会在网页区域内绘制蓝色轨迹，并像 FlowMouse 一样裁剪在页面边界内。轨迹采用 1€ 滤波（One Euro Filter）消除抖动、停顿自动收敛补偿、点数有界降采样，以及 C1 连续的二次中点曲线（三次贝塞尔绘制），并带柔和光晕与蓝色渐变。
- **超级拖拽（`super_drag`，默认开启）：** 在网页上用鼠标左键拖拽链接或选中文字时，支持 FlowMouse 默认的 `→` 超级拖拽——在页面内容区域松开时，链接在**新窗口**打开，选中文字使用 Chrome **默认搜索引擎**在**新窗口**搜索。按 `Esc` 取消原生拖拽；按住 `Ctrl` 保持原生拖放；拖到标签栏、书签栏、工具栏或页面以外松开保持原生行为。可用 `super_drag=0` 关闭，或在 `[superdrag]` 节用 `link_R`、`text_R` 等键（值支持 `open`/`openLink`/`openInNewWindow`、`search`、`none`）自定义。仅为 `http`/`https` 链接打开新窗口。
- 可在 `chrome++.ini` 的 `[mousegesture]` 节中重新映射、添加或禁用手势：手势使用 `L`/`R`/`U`/`D`（也可写 `←`/`→`/`↑`/`↓`），动作可写动作名、`command:命令ID` 或 `none`。
- 通过 `gesture_distance` 调整激活距离（逻辑像素，默认 20），通过 `mouse_gesture=0` 关闭该功能。

| 手势 | 动作 | 手势 | 动作 |
|:---:|:---|:---:|:---|
| `↑` | 向上滚动 | `↑↓` | 滚动到页面底部 |
| `↓` | 向下滚动 | `↓↑` | 滚动到页面顶部 |
| `←` | 后退 | `→↑` | 打开新标签页 |
| `→` | 前进 | `→↓` | 刷新（重新加载） |
| `↑←` | 切换到左侧或上方标签 | `←↑` | 关闭所有标签页 |
| `↑→` | 切换到右侧或下方标签 | `←↓` | 停止加载 |
| `↓←` | 重新打开刚关闭的标签 | | |
| `↓→` | 关闭当前标签页 | | |
| `→←` | 重新打开刚关闭的标签 | | |
| `←→` | 关闭当前标签页 | | |

### 便携化与启动行为
- 通过 `data_dir` 和 `cache_dir` 控制便携化数据路径。
- 通过 `command_line` 追加 Chromium 启动参数。
- 通过 `launch_on_startup` 和 `launch_on_exit` 在启动或退出时执行程序或命令。

### 浏览器环境控制
- 通过 `ignore_policies` 忽略企业策略。
- 仅在 Chrome++ 自身导致启动崩溃时再考虑启用 `win32k` 兜底选项。
- 通过 `suppress_false_upgrade_notification` 抑制便携版上错误的“已过期”升级提示。

## 配置说明
- 完整公开配置请参见 [`src/chrome++.ini`](src/chrome++.ini)。

## 许可证
[GPL-3.0-only](LICENSE)，第三方代码的许可见 [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt)。

## 致谢
- 所有 [贡献者](https://github.com/Bush2021/chrome_plus/graphs/contributors)
- 原作者 [Shuax](https://github.com/shuax/)
- 1.5.5 修改代码 [提供者](https://forum.ru-board.com/topic.cgi?forum=5&topic=51073&start=620&limit=1&m=1#1)
- [面向大海](https://github.com/mxdh/)
- [Ho Cheung](https://github.com/gz83/)
