# 运行配置与启动类型扩展 v1

主体负责配置表单、保存、源码入口标记、Run/Debug、进程组、日志及停止。启动类型负责字段定义、入口识别和生成启动计划。运行配置不是命令插件 v1 的子类型，不受命令插件单次应用执行的 10 秒限制；只有扩展的准备请求受超时限制。

## 使用方式

顶部选择配置，或选择 `Edit Configurations…` 新建、复制、删除配置。内置类型：

| 类型 ID | 行为 |
|---|---|
| `builtin.command` | 默认直接启动 Command 中的程序，Arguments 独立传递，不解释 shell 字符。启用 Run through shell 后可使用管道、重定向、`&&`，此时完整参数写入 Command。 |
| `builtin.npm` | 选择 package.json、Script、npm/pnpm/Yarn、可选管理器路径与 Node runtime。默认工作目录为该 package.json 所在目录，保留包管理器的运行语义和生命周期钩子。 |
| `builtin.python` | 选择解释器、script/module 及目标；Debug 需要该解释器安装 debugpy。 |
| `builtin.executable` | 选择可执行文件；Debug 使用可配置的 DAP 适配器，默认 lldb-dap。 |

Arguments 按空格分隔，带空格的参数使用双引号；Environment 每行 `KEY=value`，默认继承系统环境。默认禁止同一配置重复启动；可启用 Allow multiple instances。Restart 先停止旧进程组，等待退出后在同一个输出标签中重新启动，不额外创建重复标签。Run/Debug 保留已有的保存并运行、使用磁盘版本和取消选择；保存失败时不启动。

配置默认保存到应用数据目录，不修改项目。启用 Store as project file 后写入项目的 `.simple-ide/run.json`，schema `version=1`。两个位置均保存稳定配置 ID；不认识的类型仍保留其配置，安装对应扩展后可继续使用。每份文件最多 256 KiB；原子替换前校验已读取版本，遇到外部改动或未知格式拒绝覆盖。两个文件分别原子保存，不承诺跨文件事务；出错时配置窗口保留草稿。

打开 package.json 后，scripts 中的字符串属性旁显示运行图标。单击可 Run、Debug 或保存为配置。npm Debug 使用随应用分发的 MIT 授权 vscode-js-debug（固定版本 1.140.1），不依赖 VS Code；使用本机 Node runtime，自动附加 Node 子进程，支持源码映射、断点、表达式、单步和继续。调试目标为 Node/服务端进程；Vite 等工具启动的浏览器页面代码需要独立浏览器调试配置，当前未提供。入口由带源码位置的 JSON 解析获得，嵌套的同名对象、字符串内容不会被误识别。编辑时立即移除旧标记，在后台重新识别；无效 JSON 暂不显示入口。识别本身不执行项目脚本。入口识别本身不会保存配置；用户实际发起 Run/Debug 并通过草稿确认后，自动持久化本机配置。重复执行同一入口复用已保存配置，重启保留上次选择，详见下文“运行配置恢复”。

## 新增第三方类型

复制 [Node Task 示例](examples/launchers/node-task/launch.json)，通过“扩展 → 加载扩展目录”选择包含 launch.json 的目录。运行类型与命令插件、语言包使用独立清单；刷新和移除共用扩展菜单。JSON 协议不暴露 Qt/C++ ABI。扩展以当前用户权限运行，应只加载可信来源。

```json
{
  "apiVersion": 1,
  "id": "example.node-task",
  "name": "Node Task",
  "runtime": "python3",
  "entry": "provider.py",
  "debug": false,
  "filenames": ["*.task.js"],
  "fields": [
    {"key": "node", "label": "Node runtime", "kind": "file", "default": "node"},
    {"key": "script", "label": "Task script", "kind": "file", "required": true}
  ]
}
```

字段 kind 支持 text、file、directory、choice、boolean；可提供 help、default、required，choice 可提供字符串数组 choices。主体统一绘制控件、间距、按钮和 tooltip。当前支持平铺字段；不支持插件注入自定义 QWidget。最多 32 个字段，清单 256 KiB；类型 ID 唯一，入口必须位于扩展目录内。

每个请求启动一个短生命周期扩展进程，写入一份 UTF-8 JSON 到 stdin 并关闭输入；进程返回一个 JSON 对象到 stdout，诊断写入 stderr。请求含 `apiVersion: 1` 和 action：

- **choices**：输入 root、config、field，输出 `{"choices":["a","b"]}`。用于未声明静态 choices 的 choice 字段。
- **discover**：输入 file（绝对路径）、text（当前编辑缓冲），输出 entries。start/end 是 QString/UTF-16 的零基、左闭右开偏移，主体计算行号。每项包含稳定 id、name、start、end、options，类型和 Debug 能力来自清单。
- **resolve**：输入 root、mode（run/debug）、config，输出启动计划。config 包含 id、name、type、cwd、arguments（字符串数组）、environment、options、allowMultiple。

普通运行计划示例：

```json
{"program":"node","arguments":["/project/example.task.js"],"cwd":"/project"}
```

可补充 environment 对象。扩展只生成计划，不应自行启动长期应用；主体启动 program 并管理其生命周期。

标准输入输出 DAP 为默认传输。`dap.transport` 可选 `js-debug-tcp`，仅用于官方 js-debug 独立服务器：程序输出 `Debug server listening at 127.0.0.1:<port>` 后连接本机随机端口，支持 startDebugging 反向请求和独立子会话。其他 TCP 适配器需由扩展桥接为 stdio。

Debug 清单需声明 `debug: true`，resolve 返回：

```json
{"dap":{"program":"my-debug-adapter","arguments":[],"adapterId":"my-language","launch":{"program":"/project/program","cwd":"/project"}}}
```

当前提供 DAP launch：通用适配器使用 stdio，Node 调试使用上述本机 js-debug TCP 服务器。Attach、浏览器调试和远程目标不在本版范围内。主体处理 DAP 连接、断点、继续、单步和求值，扩展提供该适配器需要的 launch 参数。

失败统一返回 `{"error":"原因"}` 或非零退出码。准备请求最多 10 秒，stdin 2 MiB、stdout 256 KiB、stderr 64 KiB；识别最多 2000 个入口、输入最多约 1 MiB，嵌套 JSON 上限 64 层。请求可以取消，过期结果不进入当前界面。源码解析与扩展准备不在 GUI 线程执行；不能把长时间的构建任务放在 resolve 内。

## JavaScript 调试器分发

CMake 首次配置下载 [官方 js-debug-dap 发行包](https://github.com/microsoft/vscode-js-debug/releases/tag/v1.140.1)，校验 SHA-256；后续构建复用 build/debug。macOS 与 Windows 安装包均包含完整适配器和其 LICENSE，约 1.2 MiB 压缩包，不附带 Node 或整个 VS Code。Node 和包管理器沿用用户环境，也可在运行配置中明确指定。离线构建需预先放好已校验的完整适配器，使 `<构建目录>/debug/js-debug/src/dapDebugServer.js` 存在；CMake 将复用该目录。

上游源码及 MIT 许可：[microsoft/vscode-js-debug](https://github.com/microsoft/vscode-js-debug)。适配器按需启动，仅监听 127.0.0.1 随机端口；会话结束或 Stop 后释放，平时没有常驻调试进程。

## 运行配置恢复

运行或 Debug 请求通过保存草稿确认后，源码入口和 Current File 生成的配置会自动保存到本机配置文件，并记住项目内最后选中的配置。重启时无需重新打开源文件即可选择已有配置。重复运行同一入口复用已保存的参数，配置仍可在 Edit Configurations 修改或删除。自动保存不会改写项目共享 `.simple-ide/run.json`；失败时保留会话内配置并报告系统消息。选择 Current File 动态模式也会按项目记忆。
