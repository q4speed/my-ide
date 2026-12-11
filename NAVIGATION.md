# 代码导航与语言服务

## 当前交付：统一导航与 Web 语言支持

统一提供 Cmd + 左键（macOS）或 Ctrl + 左键（Windows）、修饰键悬停时的蓝色文字、下划线与手形光标提示、多个目标选择、前进/返回和快捷键设置。路径跳转与符号跳转共用定位与历史记录，历史按项目隔离，最多 100 个位置。项目外的文本依赖以独立只读标签打开，不参与项目保存、Git 或运行配置。

| 能力 | 当前状态 |
|---|---|
| C/C++ 定义与类型定义 | clangd，已用真实服务验证跨文件及未保存正文 |
| Python 定义与类型定义 | Pyright，已用真实服务验证跨文件及未保存正文 |
| JavaScript / TypeScript | TypeScript Language Server，跨文件导入、定义、类型、JSX/TSX、CommonJS 与项目别名 |
| Vue | 官方 @vue/typescript-plugin，与 JS/TS 共用服务；script / template 的函数、组件和类型定位 |
| 本地文件链接 | C/C++ include、Markdown 行内文件链接、HTML/Vue/XML 的 src/href，限可明确找到的本地文件 |
| 第三方语言服务 | 语言包可选 languageServer 声明，共用协议与导航界面；具体服务仍须按项目验证 |
| 其余内置语言的默认服务 | 后续阶段，不以全局文本搜索代替语义跳转 |

“导航”菜单提供转到定义（F12）、转到类型定义（Ctrl/Cmd+Shift+F12）、返回/前进（系统标准快捷键）和语言服务设置。快捷键全部注册到现有设置；Cmd/Ctrl 点击属于鼠标手势。普通点击仍定位光标。仅当前正文接入符号查询，旧版本内容不会冒充当前文档发送给服务。Markdown 标题锚点、远程 URI 以及动态构建配置的别名推断仍需后续完善。

## 服务配置与资源策略

C/C++ 默认查找 clangd，优先利用项目或 build 目录的 compile_commands.json。其他构建目录可设置 --compile-commands-dir 参数。项目本身的 CMake 构建默认导出编译命令，保证自用查看本项目时有真实编译上下文。没有完整编译信息时，跨文件、宏、依赖类型的准确性由服务能够获得的上下文决定。

Python 默认查找 pyright-langserver；程序也可配置为 Node 可执行文件，并将 Pyright 的 langserver.index.js 和 --stdio 分别放在参数行。默认优先采用项目 .venv 解释器，也可在“语言服务”中为当前项目指定其他解释器。项目根目录和存在的 src 目录作为默认分析路径，语言包明确提供的设置优先。

JS、TS、JSX、TSX 与 Vue 共用 TypeScript Language Server，会话 ID 为 javascript；发送的语言 ID 分别为 javascript / typescript / javascriptreact / typescriptreact / vue，含 .mjs/.cjs/.mts/.cts。Vue 使用官方 @vue/typescript-plugin，定义位置由插件映射回原始 .vue/.js/.ts，界面层不裁剪或重写 SFC。当前范围为代码导航，不提供补全、重命名或独立 HTML/CSS 服务。Vue 3 的 script setup 与 Options API 已验证；Vue 2 项目应在配置文件中按语言工具要求明确 vueCompilerOptions.target，并另行验证其依赖版本。

“语言服务 → JS / TS / Vue”可设置程序、参数、TypeScript SDK 和 Vue 插件目录；后两项留空时查找项目及祖先 node_modules、服务所在 node_modules 和 IDE 用户工具目录，显式路径无效会报错，不静默回退。优先使用项目 TypeScript SDK；需要包含 tsserver.js / typescript.js 的 JS SDK，TypeScript 原生版不能直接替代。JS 与 TS 的配置及别名交给服务读取最近的 tsconfig.json / jsconfig.json。默认关闭自动类型包下载与额外语法服务，不往项目中安装包。

只有 Vite 配置而没有 jsconfig 的项目，可读取项目根 vite.config.js/ts/mjs/mts/cjs/cts 中 alias 对象的静态字符串、path.resolve('src') 或 resolve(__dirname, 'src')，配置到服务的推断项目；不会执行或 import 配置文件，也不会生成项目文件。读取最多 256 KiB，最多 32 个别名，有界元数据缓存。动态函数、正则、数组、new URL 等复杂写法不猜测，应通过 tsconfig/jsconfig 声明。实际配置项目不受推断选项覆盖；Vite 配置新增、修改或删除会使 Web 服务按声明的重建策略重启。

协议初始化可选一个 workspace/executeCommand 配置屏障；确认完成后才同步文档或发送定义请求，失败/超时走现有诊断与进程清理。配置命令和重启路径由后端描述，Client 与界面不写 TypeScript 专属协议分支。

服务程序、参数、启停是本机偏好；Python 解释器按项目保存。程序支持命令名或绝对路径，每行参数保持为单独 argv，不经过 shell 拼接。打开受支持的当前文件后，空闲 600 ms 在后台准备该语言服务与当前正文；不会扫描启动所有语言服务。首次查询或带修饰键的定义预览也可直接触发准备，同一项目最多保留两种服务，空闲两分钟退出，隐藏项目和关闭项目会停止其服务。服务运行时可同步草稿，但不会代替用户保存文件，也不会应用服务返回的工作区编辑。

第一阶段使用外部服务，不自动安装或更新软件。当前开发机另在独立用户工具目录安装并配置了官方 Pyright 1.1.414、TypeScript Language Server 6.1.0、TypeScript 5.9.3 和 @vue/typescript-plugin 3.4.1；它不进入项目依赖或应用安装包。其他机器需要自行配置可用服务程序；状态与失败原因会在语言服务设置或查询消息中显示。Windows 协议与 UI 共用代码，原生安装和语言服务实测仍需在 Windows 完成。

协议按 [LSP 3.17](https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/) 实现 stdio JSON-RPC。明确协商 UTF-16 位置，支持 Location / LocationLink，以及完整和增量同步；增量服务使用覆盖旧正文范围的单条 edit，同样保留版本与 UTF-16 行列。查询前同步当前正文及同语言未保存草稿，其他未修改标签按磁盘内容读取，单文件最多 2 MiB，总同步量最多 64 文件 / 8 MiB。消息体最多 8 MiB，接收缓存最多 16 MiB，stderr 只留最近 64 KiB；初始化 20 秒超时，查询 15 秒超时。过期、取消、已关闭文档的结果不能切换页面；支持 $/cancelRequest。关闭先尝试 shutdown/exit，超时由已有进程监管层清理进程组。

## 语言包接入

高亮配置继续独立。可在 language.json 顶层添加可选字段：

```json
{
  "languageServer": {
    "languageId": "my-language",
    "program": "my-language-server",
    "arguments": ["--stdio"],
    "initializationOptions": {},
    "settings": {}
  }
}
```

program 以 ./ 开头时相对于语言包目录。参数中的 ${projectRoot} 替换为当前项目根目录；没有 shell 执行或任意变量求值。arguments 为字符串数组，最多 64 项。初始化参数和设置采用对象，默认不要求服务额外支持非导航能力。禁用语言包后，服务绑定也失效。已经设置了自定义程序/参数的本机偏好优先；设置中可以启停和修改声明了服务的语言包。

## 后续阶段

1. **已完成：统一框架 + C/C++ / Python。** 路径、手势、协议、文档同步、取消、历史和设置已形成共用模块。
2. **已完成 JS / TS / Vue 导航。** 共用 TypeScript 服务和官方 Vue 插件，已验证导入、别名、类型、组件与模板；独立 HTML/CSS 语义服务仍待后续接入。
3. **Go / Rust / Java / Shell / CMake。** 分别补项目根识别、构建与环境配置、后台服务适配，并修正 Go/Rust 目前复用 C/C++ 高亮 ID 的历史划分。
4. **JSON / YAML / XML / Markdown / SQL。** 按各语言实际语义处理 schema、引用、锚点、脚本或数据库对象。SQL 不能在没有 schema/连接配置时承诺表结构跳转；不会自动连接数据库。

每一批都需真实服务验证及 UI 回归，再标记该语言完成。后续服务复用现有协议与交互层，不在 Editor 中新增逐语言判断或靠文本匹配猜类、类型和定义。


## 外部修改与验证

复用 Workspace 已有的文件修订监控，不另起递归目录扫描。外部新增、修改、删除会发送 watched-file 事件并同步当前分析版本；一次变化超过 512 个文件时丢弃服务状态，在下一次查询重新建立，避免积压事件。C/C++ 适配在依赖变化后设置 forceRebuild / wantDiagnostics，并等待相应文档版本的分析通知，避免从旧的预编译状态返回位置；这部分使用 [clangd 的明确协议扩展](https://clang.llvm.org/extra/doxygen/structclang_1_1clangd_1_1DidChangeTextDocumentParams.html)，不将后端细节写进 Editor。

验证包含模拟服务的分片帧、取消、文档语言切换、无效消息处理，真实 clangd/Pyright/TypeScript 服务与 Vue 插件的跨文件定义、类型定义、未保存正文和外部依赖变动后行号更新，以及 Cmd/Ctrl 点击、多目标菜单、前进/返回、外部只读标签和设置入口。语言服务可选测试由本机配置决定；没有对应服务的构建环境仍可运行协议与 UI 测试。

## 跳转响应策略

当前文件后台准备服务，Cmd/Ctrl 悬停防抖为 75 ms。同一符号悬停与点击共用一次进行中的请求，点击只将它升级为跳转；准备完毕的最近一个目标在两秒内直接复用，点击前检查目标文件时间和大小。正文、依赖通知、项目、扩展和服务设置变化会使结果失效。缓存只保留一处结果，不构建额外全文索引。正常查询与成功跳转不写系统消息，错误和无结果仍有反馈。首次启动或大型项目解析仍受语言服务准备时间影响。

悬停反馈使用独立临时显示层，松开修饰键、移出符号、切换窗口或编辑正文后撤除，恢复原本语法颜色；不更改正文或词法样式。按键由应用级事件过滤器观察，允许编辑器没有键盘焦点时按下或松开 Command/Ctrl。按住 Command/Ctrl 悬停文字即立即显示提示，不等待目标解析，也不要求该语言具备定位服务；后台预取仅用于加速点击。提示不保证存在可跳转目标。

Web 回归同时覆盖有 tsconfig 的配置项目和只有 Vite 的推断项目，包括 jsconfig 子项目、目录 index、CommonJS、UTF-16、TSX、Vue Options API、JS 导入 Vue、未保存 TS 与 Vue 草稿联动、依赖更新后行号改变及取消。原生界面测试验证 Vue 跳到现有 TS 草稿标签、返回历史、只启动一个共享服务及设置界面。当前 frontend 项目的 Vite 别名已作只读实测。
