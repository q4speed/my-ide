# Simple IDE 交付与构建

当前开发版本：**0.1.48**。这是持续自用验证的桌面应用；实现边界见 [技术架构](ARCHITECTURE.md)，产品行为见 [概要设计](DESIGN.md)。最新版本号以 CMakeLists.txt 为准。

## 当前状态

| 能力 | 已有实现与验证 | 尚需验收或后续扩展 |
|---|---|---|
| 项目与代码审阅 | 多项目标签、最近项目、活动项目恢复；文件树颜色、展开状态记忆、Git HEAD/手动快照、旧文浮层和内容对比 | 更大真实项目及长时间连续使用验证 |
| 修改历史与草稿 | 72 小时观察记录、固定版本比较、编码和原子保存、外部变化冲突时保留草稿 | 极端磁盘压力及恢复流程的实机回放 |
| Git | add 预览、选择文件 commit、分支管理、可选择分支的 push、Git Log、进度和系统消息 | 更多远程认证环境及复杂仓库场景 |
| 运行与调试 | 多种运行类型、源码运行入口、配置自动保留、同标签 Stop→Start 重启；Python/debugpy、Node/js-debug、可执行文件 DAP | 浏览器调试、Attach 和远程目标 |
| 交互终端 | 原生 PTY/ConPTY 与 libvterm；macOS 已验证 Ctrl+C、方向键、中文、备用屏幕、尺寸变化及进程清理 | Windows ConPTY 原生交互验收、更多交互程序兼容性 |
| 阅读与布局 | Markdown 编辑/预览/对比、原生阅读排版；双击标签最大化；工具面板像素尺寸与内容对比比例分别记忆；主窗口大小位置恢复 | Markdown 代码块语法着色、引用装饰线及大图自适应 |
| 语言与扩展 | 内置高亮、命令插件、语言包及第三方启动类型；JSON 契约与示例 | 完整 TextMate 兼容、LSP 补全/跳转、自定义预览器 |
| 安装与分发 | Apple Silicon 应用与 DMG 本地打包、签名检查；Windows x64 手动构建工作流和安装器配方 | Windows 原生构建/安装/升级、干净 macOS 安装、正式签名与公证 |

0.1.48 最近一次 macOS Release 回归 **48/48 通过**；相关 Markdown 排版、滚动与编辑器测试的 ASan/UBSan 检查通过，原生窗口检查覆盖实际排版及持续滚动/缩放。sanitizer 使用立即失败设置，Qt 环境关闭 leak detection，不能据此宣称无泄漏。macOS 检查不替代 Windows 原生验收。

## macOS 本地构建与启动

需要 Xcode Command Line Tools，以及 C11/C++20 编译器、CMake、Qt 6 Widgets/Concurrent/Network、QScintilla for Qt 6、SQLite 和 Git。使用当前 Homebrew 配方：

```sh
brew install qtbase qscintilla2 cmake
./packaging/macos/bundle.sh
./tools/open-latest.sh
```

`bundle.sh` 配置 Release、构建并将 Qt、QScintilla、调试适配器及许可证放入应用包。当前产物文件名沿用 `dist/Sample IDE.app`；也可在 Finder 中双击。`open-latest.sh` 先请求旧实例正常退出，保留保存和停止确认，再打开该应用。脚本仅在应用包不存在时自动构建；更新代码后应先重新运行 `bundle.sh`。

首次配置 CMake 会下载并校验固定版本的 js-debug 适配器，后续复用构建缓存；Node、包管理器及其他语言运行时沿用本机环境。离线准备方法见 [启动类型扩展](LAUNCH_PROVIDERS.md)。libvterm 随仓库提供，无需另行安装。

需要 DMG 时，在应用打包完成后执行：

```sh
hdiutil create -ov -format UDZO -volname 'Simple IDE' \
  -srcfolder 'dist/Sample IDE.app' dist/Sample-IDE-macOS-arm64.dmg
hdiutil verify dist/Sample-IDE-macOS-arm64.dmg
```

本地打包采用 ad-hoc 签名并校验；尚未完成正式 Developer ID 签名与公证。

## 回归检查

```sh
./tools/check.sh
IDE_BENCHMARK=1 ./tools/check.sh
```

第一条执行架构依赖检查、Release 构建及全部 CTest；第二条额外运行 1000、10000、30000 文件基准。若 Qt 尚未被 CMake 找到，可先用 `bundle.sh` 完成配置。心跳间隔不是输入延迟或 FPS，性能比较须保持平台、构建配置及工作负载一致。

验证要包含真实项目中的保存冲突、连续外部写入、目录增删、双向滚动、布局冷启动、运行/调试停止与重启、终端交互及大批量日志。可能丢失用户修改、无法清理进程或导致安装后不能启动的问题应先处理。

## Windows 与正式发布

[Windows 工作流](.github/workflows/windows.yml) 仅通过 GitHub Actions 的手动入口触发，commit/push 不会自动运行。工作流安装 UCRT64 的 Qt、QScintilla、SQLite 和工具链，执行构建与测试，再使用 Inno Setup 生成 x64 EXE；版本来自 CMake。

当前没有 Windows 原生构建和安装验收证据，因此不能标记为已完成双平台发布。发布前须补齐 Windows 实机安装/升级/终端检查、干净 macOS 安装，以及正式签名、公证和许可证核对。GPL-3.0-only 源码、构建步骤与相应第三方许可证应与发布版本对应。
