# 开发命令插件

宿主技术栈选用 C++20、Qt 6 Widgets、Scintilla 和 CMake。命令插件在独立进程中运行，通过 UTF-8 JSON 交换数据，作者无需编译 IDE 或链接 Qt。当前仓库提供协议 v1 的开发工具和示例。桌面宿主已实现“扩展 → 加载扩展目录”、刷新与移除，命令也可在快捷键设置中绑定。

复制 examples/plugins/line-count 作为起点。在 plugin.json 中指定 apiVersion、唯一 id、名称、运行时、入口文件和命令列表。开发工具扫描指定目录的直接子目录，只读取清单。调用命令时才启动进程，以插件目录为工作目录。开发工具中的 python3 使用自身 Python 3；桌面宿主从系统 PATH 查找运行时，其他运行时同样使用本机可执行程序，例如 node。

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

独立进程以当前用户权限运行，属于进程隔离，不是权限沙箱。宿主在后台执行插件，界面保持可操作。v1 的扩展点是命令；文件预览和调试适配器需要各自的协议。

添加语言高亮请使用[语言包 v1 契约](LANGUAGE_PACKS.md)，可引用内置 lexer 或提供自己的语法文件。

桌面 v1 限制：清单最多 256 KiB；包 ID、命令 ID 使用字母、数字、下划线、点和连字符，包 ID 不可重复；入口必须在包目录内。加载失败保留原有效注册，不部分替换。稳定快捷键 ID 为 `plugin/<包 ID>/<命令 ID>`。

单次请求的选区最多 128 Ki 字符，JSON 输入最多 1 MiB；运行最多 10 秒，stdout 最多 256 KiB、stderr 最多 64 KiB，运行期间超量即停止。响应必须是含字符串 message 的 JSON 对象，message 最多 4096 字符，超限或解析失败进入系统消息。每项目最多 4 个执行或排队任务，工作池 2 线程，关闭项目取消任务并清理进程组。

新增运行类型、配置字段和源码运行入口请使用独立的 [运行扩展 v1](LAUNCH_PROVIDERS.md)，示例位于 `examples/launchers/node-task`。
