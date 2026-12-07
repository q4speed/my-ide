# Sample IDE

轻量原生桌面代码工作台。用“打开项目”选择文件夹，然后从左侧打开文件。默认比较 Git HEAD；普通目录可通过“比较基线 → 记录当前磁盘快照”开始审阅。点击改动处的“修改前”展开旧文；“最近修改”记录工作区打开期间观察到的变化，保留 72 小时。源码编辑支持 UTF-8、语法高亮、查找和保存。

“设置 → 外观”可分别选择本机已安装的界面字体和代码/终端字体，支持中英文预览与“系统默认”，保存后立即应用并在重启后保留。

界面和代码默认使用 15 pt 字号。“设置 → 外观”可调整为 10–32 pt，重启后保留。macOS 可用 Cmd+=、Cmd+- 调整，Cmd+0 恢复默认值。

Cmd/Ctrl+Shift+F 呼出项目搜索窗口，可选择整个项目或目录（自动带入当前目录，可修改），支持区分大小写、正则、整词和扩展名过滤。结果直接显示在弹窗内，点击定位后收起。快捷键可在“设置 → 快捷键”调整并保存；Cmd/Ctrl+F 在当前编辑器内查找，Esc 收起。Cmd/Ctrl+P 按文件名或路径快速打开。

Markdown 文件支持“编辑 / 预览 / 对比”切换，默认对比，编辑后自动刷新预览；视图选择会记住。支持标题、列表、表格、代码块与本地图片。

## Git 操作

“文件 → 克隆仓库”支持 HTTPS 和 SSH。“设置 → Git”可配置当前仓库或当前用户的提交姓名与邮箱；远程认证沿用本机 Git 凭据助手或 SSH 密钥。“Git → 拉取当前分支”使用快进合并。“Git → 提交更改”支持暂存、取消暂存、核对暂存差异后提交。提交保存在本地仓库。

## 运行与扩展

- “运行”在项目目录启动输入的命令并记住配置。运行项目、终端和调试都有独立输出页。双击日志里的文件位置可跳到源码。
- Python 调试需要选择安装了 debugpy 的解释器，原生可执行文件需要 lldb-dap。F9 切换当前行断点，调试控制台支持继续、单步和表达式求值。
- “扩展 → 加载扩展目录”可选择 examples/plugins/line-count 或 examples/languages/miniflow。插件使用当前用户权限。Git 比较及行差异需要系统可调用 git。
- 快捷键按系统习惯：保存 Cmd/Ctrl+S，查找 Cmd/Ctrl+F，下一处匹配 Cmd/Ctrl+G 或 F3。

## 从源码构建

需要 C++20、CMake、Qt 6 Widgets/Concurrent、QScintilla for Qt 6 和 SQLite。macOS 安装 Homebrew 依赖后运行：

~~~sh
brew install qtbase qscintilla2 cmake
./packaging/macos/bundle.sh
ctest --test-dir build --output-on-failure
~~~

可双击 dist 中的 Sample IDE.app。Windows x64 构建、测试及安装包生成步骤见 [.github/workflows/windows.yml](.github/workflows/windows.yml)。项目采用 [GPL-3.0-only](LICENSE)。
