# 语言包 v1 设计契约

语言作者可从 [MiniFlow 示例](examples/languages/miniflow/language.json) 开始：修改语言 ID、后缀和语法文件，在 IDE 的扩展入口加载该目录，再打开示例源文件。桌面宿主已支持此流程。语言包使用 language.json，命令插件使用 plugin.json；两者独立注册和版本化。

每份 UTF-8 JSON 清单描述一种语言。必填 apiVersion（整数 1）、id（稳定且唯一）、name（显示名）、syntax（一个提供者）。extensions 是带点的后缀列表；filenames 是可选的完整文件名列表。至少提供一项识别规则。完整文件名优先，其后按最长后缀匹配，自定义规则优先于内置规则。提供者有两种：

| syntax.kind | 字段和语义 |
|---|---|
| lexilla | lexer 引用宿主公布的 lexer ID。可选 keywordSets 按该 lexer 的关键字组编号提供补充词，例如 {"kind":"lexilla","lexer":"sql","keywordSets":{"0":["acme_select"]}}。合并范围仅限当前语言。 |
| textmate | path 指向包内 UTF-8 .tmLanguage.json。v1 支持 scopeName、patterns，以及带 name 的 match 或 begin/end 规则、嵌套 patterns 和 repository 内的本地 #规则引用。正则使用 Qt QRegularExpression（PCRE2）语义，并非完整 Oniguruma / TextMate 兼容实现。可显式声明 `regexEngine: "qt"`，其他引擎会被拒绝。外部 grammar 引用、注入、捕获分组着色等超出首版范围，加载器需明确报告不支持的构造。 |

宿主加载时检查版本、ID、提供者、规则引用与正则有效性。解析后的语法路径必须仍位于包目录内。重新加载先验证完整新版本，再替换注册项；错误定位到文件与规则，并保留原有效版本。纯描述包不执行作者代码。语言包增加新的语法时无需编译宿主。

高亮结果是带 scope 的文本范围。宿主按 scope 前缀映射语义主题（例如 keyword、string、comment、constant.numeric），未知项继承最近可识别的上层样式。当前文档与旧文分别保存逐行解析状态，并共享同一份语法与主题。后台着色按版本提交结果，限制语法规模、嵌套深度与匹配开销；超限时保留正文可读并给出诊断。

加载高亮包只注册文件识别与着色规则，不会同时安装补全、跳转或调试能力。当前运行与 DAP 调试通过独立的 [启动类型扩展](LAUNCH_PROVIDERS.md) 提供；LSP 补全与跳转属于后续扩展。

当前不支持 captures、beginCaptures、endCaptures、while、applyEndPatternLast、外部 grammar 引用或无终止的循环 include；清单/语法各限 256 KiB、规则数 512、嵌套 64 层。内置 lexer ID 为 cpp、python、java、javascript、bash、sql、html、css、json、yaml、xml、markdown、cmake；keywordSets 使用组编号 0–8。自定义语法逐行缓存，在工作线程解析，旧修订结果不应用到新正文。超长行、大文件或解析预算超限时退化为可读纯文本并在系统消息报告。
