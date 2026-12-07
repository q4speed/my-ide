# 开发命令插件

宿主技术栈选用 C++20、Qt 6 Widgets、Scintilla 和 CMake。命令插件在独立进程中运行，通过 UTF-8 JSON 交换数据，作者无需编译 IDE 或链接 Qt。当前仓库提供协议 v1 的开发工具和示例。桌面宿主尚未实现。

复制 examples/plugins/line-count 作为起点。在 plugin.json 中指定 apiVersion、唯一 id、名称、运行时、入口文件和命令列表。开发工具扫描指定目录的直接子目录，只读取清单。调用命令时才启动进程，以插件目录为工作目录。python3 使用开发工具自身的 Python 3，其他运行时使用本机可执行程序，例如 node。

列出和测试命令：

```sh
python3 tools/plugin_dev.py examples/plugins
python3 tools/plugin_dev.py examples/plugins sample.line-count/count --selection "hello"
```

每次调用启动一个进程，向标准输入写入一行 JSON 并关闭输入。selection 是用户选中的文本，无选区时为空字符串。

```json
{"command":"count","selection":"hello"}
```

插件成功时以 UTF-8 向标准输出写一行 JSON 并以 0 退出。诊断信息写入标准错误。开发工具的超时时间为 10 秒。

```json
{"message":"选中了 1 行"}
```

仅对信任的插件运行开发工具。独立进程以当前用户权限运行。桌面端计划提供“加载插件目录”和刷新命令，使用 Qt 的异步进程接口，以便执行插件时仍可输入和滚动。v1 的扩展点是命令；文件预览和调试适配器需要各自的协议。

添加语言高亮请使用[语言包 v1 契约](LANGUAGE_PACKS.md)，可引用内置 lexer 或提供自己的语法文件。
