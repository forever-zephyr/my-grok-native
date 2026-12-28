# My Grok Native

[![GitHub Actions](https://github.com/forever-zephyr/my-grok-native/actions/workflows/build.yml/badge.svg)](https://github.com/forever-zephyr/my-grok-native/actions/workflows/build.yml)

My Grok 的独立轻量版，使用 C++17 共享聊天、账号、网络和存储逻辑。Android 使用 Kotlin、Jetpack Compose 与 Material 3 Expressive。Windows 使用原生 Win32 Unicode 控件。无需本地后台服务、WebView 或 Electron。

这是独立开发的第三方客户端，沿用 My Grok / [RikkaHub 3.4.1](https://github.com/rikkahub/rikkahub/tree/3.4.1) 的 [AGPL-3.0](LICENSE) 开源许可。与 xAI 和 OpenAI 均无隶属关系。

## Linux x64 命令行

从 Build and test 下载 MyGrok-linux-x64，解开内层 tar.gz 后运行 ./mygrok -h。musl 静态 ELF 使用系统 CA 文件 /etc/ssl/certs/ca-certificates.crt。版本来自 VERSION，Windows 标题、Android 顶栏和 CLI 同步显示。Windows 与 Linux 独立程序超过 20 MiB 时自动用校验过的开源 UPX 压缩并复测。

~~~sh
./mygrok --version
./mygrok local CPU local
./mygrok ask "你好"
./mygrok history
./mygrok --chat 对话ID ask "继续"
./mygrok api 工作 grok-4.7 socks5h://localhost:1080
./mygrok models
./mygrok export ./backup.json
./mygrok import ./backup.json
~~~

使用 `mygrok login 工作 --consent` 在本机浏览器完成 ChatGPT 套餐授权。用 `mygrok model 模型ID` 切换默认模型，`mygrok logout --confirm` 退出当前账号。api 和 login 都接受可选代理地址，代理认证通过 MYGROK_PROXY_AUTH 传递。数据库限本人访问（权限 600），同一时间仅允许一个 CLI 进程操作。

命令行默认使用当前账号。用 accounts 查看 ID，use ID 切换。--owner ID 指定账号，--db 指定数据库。API 密钥和本机密码可在终端隐藏输入，自动化可用 MYGROK_API_KEY 和 MYGROK_VAULT_PASSWORD。凭据由共享加密模块保护，聊天记录以明文保存在个人数据目录。设置 MYGROK_BACKUP_PASSWORD 后导出加密备份，导入时提供相同密码，未设置时导出明文。exec 从标准输入读取一条引擎 JSON 命令并返回 JSON，只传入你自己审核过的命令。诊断用 -d，终端颜色另加 -color。

## 下载与第一次使用

1. Android 正式签名包在 [Android APK Release](https://github.com/forever-zephyr/my-grok-native/actions/workflows/android-apk-release.yml) 的 `release-apk` 制品中。Windows 和 Android 预览包请打开 [Build and test](https://github.com/forever-zephyr/my-grok-native/actions/workflows/build.yml)。登录 GitHub 后选择对应运行，在 Artifacts 中下载压缩包。
2. Windows 10/11 x64 解压后运行 `MyGrok.exe`。Android 8.0 及以上的 ARM64 手机安装压缩包内的 APK。应用 ID 为 `dev.mygrok.nativeapp`，可与旧版共存。
3. 无需密钥时，点「官网模式 · 无需 API Key」创建本地记录。使用 API 时，Android 点「添加账号」，Windows 点左栏「添加 → 添加 API 账号」，输入名称和个人 [Grok API Key](https://console.x.ai/team/default/api-keys)。先用默认模型 `grok-4.7`，或填写账号可用的模型 ID。可以先点「测试连接并获取模型」，选择模型后再保存。
4. 切换账号时，列表只显示当前账号的对话。新建对话使用该账号的默认模型，旧对话保留原模型，也能单独切换。Windows 支持 `Ctrl+Enter` 发送、`Ctrl+N` 新建对话。
5. 「退出账号」清除本机保存的密钥和代理认证，保留历史。「删除账号」同时删除该账号的本地对话。需要在服务端撤销密钥时，请到官方控制台操作。

**API 独立计费**。Grok 使用[官方 API](https://docs.grok.com/developers/quickstart)，尚未接入 Grok 个人订阅 OAuth、GitHub 登录或网页会话。0.18.0 支持 ChatGPT 历史增量导入、套餐授权、连接本机 llama.cpp 服务、Android 接收文本分享、官网对话快捷入口、官网模式和离线问答记录、多账号搜索与切换、代理快选、连接测试、表格与代码块阅读、本机图片预览、用量统计、阅读主题、可编辑快捷开场、手动重试、消息收藏、对话目录、流式滚动控制、对话内查找、引用、按轮删除、代码块复制、文件夹和批量移动、本地文字草稿、按账号和对话设置上下文、旧版候选消息与附件迁移、图片、文档、指定的服务端工具和系统语音。

**首次从预览包换到正式签名包前，请先导出备份。** Android 预览包使用临时调试证书，不能直接覆盖安装不同证书签名的包。确认备份已保存在应用之外后再卸载旧包，安装正式包并导入备份，重新登录或补填密钥。后续请使用相同签名且版本号不降低的正式包。Windows 程序未做代码签名。

## 用 ChatGPT 账号聊天

1. Android 在首页或账号列表点「Continue with ChatGPT」，Windows 在「添加」菜单选择同名入口。给账号或工作区取一个本地名称。可单独配置 HTTP 或 SOCKS5H 代理，代理认证仅应交给可信代理。系统浏览器使用自己的网络设置，应用的授权交换、模型、聊天和撤销请求走该账号的代理。
2. 继续后在系统浏览器完成 OpenAI 登录及套餐授权，五分钟内返回应用查看结果。仅符合资格并授予套餐权限的账号可以聊天，可用性受预览范围、地区和工作区政策影响。若仅完成身份登录，可通过「编辑」再次授权。不同工作区请分别添加，重新登录会核对原身份。
3. 新账号默认使用服务端返回的第一个可见模型。Android 点顶部模型，Windows 点「刷新」后选择并切换。当前仅支持文字。提问、所选本地上下文和已启用的提示词通过流式 Responses API 发送，设置 `store=false`。不自动同步 ChatGPT 官网历史，聊天失败时不会改用其他计费方式。
4. 聊天消耗 ChatGPT 套餐额度，可能使用点数。在「用量统计」或 Windows 的「用量」中打开 [ChatGPT 用量管理](https://chatgpt.com/settings/usage)。本机统计仅覆盖本应用成功保存的回复。
5. 退出时尝试撤销授权并清除本机令牌和代理认证，保留历史和重新登录所需的注册映射。若未确认撤销，请在 ChatGPT 设置中断开应用。备份只含本地配置和历史，导入后需重新登录。删除账号会删除本地映射。

采用 OpenAI 的[开源应用授权流程](https://developers.openai.com/siwc/token-sharing-open-source/sign-in)。使用每次安装独立的主机标识、动态客户端注册、PKCE S256、随机 state 和 nonce、仅限 127.0.0.1 的临时回调及官方 JWKS 签名验证。注册映射和可续期凭据分别由 Android Keystore 或 Windows DPAPI 保护，域名固定，不接受导入网页会话。Windows 同一数据目录仅允许一个实例运行，避免同时续期。CI 使用临时 RSA 密钥和模拟服务验证协议，不连接真实账号。

## 从 ChatGPT 同步历史（手动、单向）

[官方登录权限](https://developers.openai.com/siwc/token-sharing-open-source)不包含 ChatGPT 历史。同步需要你选择一个[官方导出文件](https://help.openai.com/en/articles/7260999)。本机新增或删除的对话不会写回官网。

1. 在 ChatGPT 的「设置 → 数据控制 → 导出数据」申请导出，收到下载链接后保存到本机。导出权限受账号和工作区政策限制。
2. 切换到目标 ChatGPT 账号，Android 在「对话历史」或「账号与备份」点「同步 ChatGPT 历史」，Windows 点输入框上方的「同步官网历史」。核对目标名称后选择导出的 ZIP，或单独选择 `conversations.json`、[带编号的分卷](https://help.openai.com/en/articles/9106926)。文件和账号的归属需要自己核对。
3. 同步后打开对话即可查看，获得套餐权限后可继续聊天。新增对话采用当前账号的默认模型。同步不发网络请求，不消耗额度。续聊时按本机上下文设置发送历史。下一次更新请重新导出并选择新文件。

只读取当前分支中可见且配对的文字问答，跳过未选分支、系统消息、工具调用、媒体和未完成回复。ZIP 只读取根目录中的对话 JSON，不解压到磁盘。文件最大 1 GiB，对话 JSON 合计最大 256 MiB，单次最多 5 万条对话。单条对话超过 8 MiB、问答超过本机长度限制或分支无法解析时会跳过。文件损坏或主动取消会回滚本次写入。

重复或较旧的相同问答会跳过。官网在原对话后增加问答时，本机没有分歧或草稿就直接追加，否则另存为「官网分支」，保留原对话、草稿和标题。官网删除记录不会删除本机副本。本机删除整条对话后，再次选择含它的文件会重新导入。同步标记仅保存来源 ID 和问答内容的 SHA-256 摘要，随 Native 备份迁移，恢复这类备份需要 0.18.0 或更新版本。本地对话是明文，请妥善保管设备和导出包。

## 官网模式与离线问答记录

1. 在首页或账号菜单选择「官网模式 · 无需 API Key」。Windows 也可以点左栏「添加」。取一个本地名称后保存。
2. 点「打开 Grok 官网」，在官方 App 或浏览器中登录。也可以先在本客户端写好问题，再点「复制提问并打开官网」，在官网选择对话、粘贴并发送。
3. 复制官网的回答，返回本客户端，点「记回复」并粘贴，确认后点「保存问答」。Windows 也可以按 `Ctrl+Enter` 打开回复框。已有的问答可以完全离线录入。
4. 手动保存的内容追加到当前对话末尾，可搜索、收藏、整理到文件夹、导出 Markdown，或用 JSON 备份恢复。提问最多 64 KiB、回答最多 1 MiB，按 UTF-8 计算。从 0.20.1 起，未保存的回复与提问按账号和对话暂存。Android 停笔约半秒时保存，Windows 在回复框点「返回」暂存。下次打开对应对话点「续写回复」即可继续。清空回复后返回可移除回复草稿。

**回复草稿以明文保存在本机 SQLite**，不会加入全局搜索、备份、Markdown 或 WebDAV。点「保存问答」后才写入历史并清除匹配的草稿。旧版数据库首次打开时自动升级，原有提问草稿保留。

官网模式打开 [Grok 官网](https://grok.com/) 或你绑定的官网对话，不把问题拼入网址。点击复制会将提问放入系统剪贴板，请留意系统的剪贴板历史和跨设备同步设置。应用不读取浏览器 Cookie，不自动发送、抓取或同步对话。官网账号、模型、网络和订阅由外部应用管理，切换本地名称不会切换官网账号，也不会套用 API 账号的代理。

官网记录明文保存在本机，回复标注为手动记录，不计入 API 用量。删除本地记录不会影响官网。包含官网记录的备份需要 0.15.0 或更新版本。若与旧客户端交换数据，可单独导出 API 账号。

[官方账号说明](https://docs.grok.com/developers/faq/accounts)区分 Grok 与 API 的计费。[Grok Build OAuth 应用](https://docs.grok.com/build/agents-window/security/oauth-applications)目前面向特定合作伙伴，未在本项目中接入。

### 继续已有的官网对话

在已保存的官网记录中，Android 点「对话设置」，Windows 点「官网链接…」。粘贴浏览器地址栏中的 `https://grok.com/c/<UUID>`，保存后可点「继续官网对话」。只接受此格式的对话地址，不接受公开分享页、查询参数或片段。链接仅保存在这台设备上，不进入备份。可以移除入口，不会删除问答。

是否需要重新登录由浏览器或官方 App 决定。本应用不能导入登录凭据。请先在官网确认账号和对话，再粘贴提问。

### Android 接收文本分享

从其他应用将纯文本分享给 My Grok，点「查看分享」核对内容与目标对话，选择追加到提问草稿。官网模式下，如果已有提问，也可以追加到待保存的回复，然后确认「保存问答」。不会自动发送或覆盖原文。可先点「稍后处理」切换对话。每次暂存一条，进程退出后未处理的分享会丢失。分享内容受 Android 系统大小限制。

## 本机文字模型

此模式连接同一台设备上单独运行的 [llama.cpp 服务器](https://github.com/ggml-org/llama.cpp/tree/master/tools/server)。客户端不包含模型、推理服务或下载器。手机上的 `127.0.0.1` 指手机自身。

1. 使用可信来源的 llama.cpp 和适合设备内存的 GGUF 模型。在本机启动服务，例如 `llama-server -m model.gguf --host 127.0.0.1 --port 8080 --alias local`。
2. Android 在首页或账号菜单点「本机模型 · llama.cpp」，Windows 点「添加 → 本机模型」。填写与 `--alias` 一致的模型名，默认 `local`。保存后可从模型菜单刷新列表。
3. 支持文字流式回复、停止、上下文、分支、历史和备份。模型文件不随备份迁移，含本机模型配置的备份需要 0.16.0 或更新版本。暂不支持附件和云端工具，不计入 Grok API 用量。

本机模式只访问 `http://127.0.0.1:8080/v1/models` 与 `/v1/chat/completions`。不携带密钥、不使用代理、不跟随重定向，连接失败不会转到云端。回环 HTTP 不验证服务身份，**请确认端口由你信任的服务占用**。发送后该服务会收到提问、选定历史和启用的系统提示词。

## 多账号与连接测试

- Android 点顶部账号名，Windows 点左栏账号下拉框。可同时保留多个 API 账号，分别配置密钥、代理和默认模型。列表显示连接方式、模型、待填密钥和新对话草稿提示。下次打开应用时恢复上次选中的账号。
- Android 在账号列表输入关键词，Windows 点「账号…」或按 `Ctrl+K`，可按账号名、模型或连接方式筛选。Windows 还可按 `Ctrl+1` 至 `Ctrl+9` 选择下拉列表中的前九个账号。重复选择当前账号会保留打开的对话。
- 切换账号前自动保存文字草稿。如果还有未发送的附件或已选工具，会先询问是否清空。Android 可以直接编辑其他账号，保存后继续当前对话。
- 添加或编辑时选「直连」「HTTP」或「SOCKS5」，按需补全地址。手动测试使用当前表单，密钥留空时使用此账号已保存的密钥。测试只请求官方模型列表，可随时停止，不发聊天消息，也不会写入账号配置。改动密钥、地址或认证后，原测试结果失效。
- 成功后显示连接方式、请求耗时与可选模型数。Android 点模型标签，Windows 从模型下拉框选择，最后点「保存账号」。测试成功只说明此次能获取模型列表，具体模型的推理权限、额度和后续连通性仍需单独确认。

### 0.20.0 账号整理和快捷切换

Android 点顶部账号名 →「整理」，Windows 点「账号…」或按 `Ctrl+K`，选中一行后点「整理所选」。每个账号有一个分组、标签文本、备注和置顶开关。账号选择面板优先显示置顶账号，同类按最近切换顺序排列。Android 可点分组筛选，两端可输入分组、标签、备注或账号关键词。Windows 主窗口下拉列表及数字快捷键沿用原有顺序。

分组、标签、备注分别最多 96、192、512 个 UTF-8 字节，均为单行文字。整理信息和最近使用顺序只在本机数据库保存，随账号删除，不进入备份、WebDAV 或模型请求。不要在备注中填写凭据。切换官网记录只切换本地数据，浏览器的登录状态由浏览器管理。

### 批量新增账号

在账号面板点「批量导入」，选择 UTF-8 文件，或粘贴带表头的 CSV 或 JSON 对象数组并点「预览清单」。核对名称、类型、模型、代理、分组、标签、备注和重名项，再确认新增。只新增名称不同的账号，已存在或同一清单内重复的名称按大小写精确匹配并跳过。预览区分「本机已有」和「清单内重名」。CSV 错误提示给出原始行号，JSON 字段错误给出数组项号，语法错误提示字节位置。同一对象中重复的字段名会被拒绝。确认前重新核对预览，清单或重名结果变化时取消整批写入。清单最多 512 KiB、256 行，导入后账号总数最多 256 个。

~~~csv
name,type,model,proxy,group,tags,note
个人,web,,,日常,常用,"官网, 手动记录"
项目,api,grok-4.7,socks5h://localhost:1080,工作,项目组,待填密钥
本机,local,local,,开发,离线,本机服务器
~~~

~~~json
[{"name":"个人","group":"日常"},{"name":"项目","type":"api","model":"grok-4.7"}]
~~~

只接受示例中的七个字段，只有 `name` 必填。CSV 每行一条，含逗号的值用双引号包裹，内部双引号写两次。默认类型为 `web`，模型固定为 `grok-web`。`api` 默认模型为 `grok-4.7`，`local` 默认模型为 `local`。仅 `api` 可指定代理。清单不接受密钥、代理密码或登录令牌，API 账号导入后请在编辑页单独补填密钥。现有配置文件和备份继续使用「导入备份」。

### 批量修改代理

在账号面板点「批量代理」，选择 Grok API 账号，输入 HTTP 或 SOCKS5 地址，留空改为直连。Android 可先筛选再选中全部匹配项，改变筛选不会清空已选项。点「核对更改」查看所有选中账号的原地址、目标地址和变更数量。预览不读取密钥。确认时再次核对清单，如果账号名、原地址或目标有变化，需要重新预览。地址不变保留原认证，变更时清除旧代理认证并逐个重新保护原 API Key。任何一项失败都回滚。本机模型、官网记录和 ChatGPT 授权账号不在此列表中。

### 跨账号全局搜索

Android 从「历史」或账号面板点「全局搜索」。Windows 在 `Ctrl+K` 面板输入关键词后点「全局搜索」，也可在左栏搜索框输入后按 `Ctrl+Shift+F`。普通「搜索」仍按当前账号和文件夹过滤。全局搜索只查询本机标题及当前选中的问答版本，忽略 ASCII 大小写，不含草稿、附件原文和未选中的候选版本。每个对话显示最近一个命中，正文匹配优先于仅标题匹配，每页 30 条。打开结果后切换到所属账号，正文命中会定位到原轮次。数据量较大时，Android 可点「停止搜索」，Windows 可点左栏「停止」。取消不会切换账号或修改问答。

Linux 示例

~~~sh
./mygrok batch accounts.csv
./mygrok batch accounts.csv --confirm
./mygrok accounts
./mygrok --owner ACCOUNT labels 工作 备用 "下周核对" pin
./mygrok proxy http://localhost:8080 ID1 ID2
./mygrok proxy http://localhost:8080 --confirm ID1 ID2
./mygrok proxy direct --confirm ID1 ID2
./mygrok search 预算 1
~~~

CLI 的 `batch` 和 `proxy` 默认只预览，传入 `--confirm` 才写入。两次命令独立读取当前文件和数据库，请在预览和确认之间保持输入不变。共享实现见 [directory.cpp](core/directory.cpp)，通过 SQLite 事务按账号 ID 更新，搜索使用现有对话和轮次索引，不额外复制正文。回归用例见 [directory.cpp 测试](tests/directory.cpp)。

## 代理与存储

- 每个账号可分别选择直连（留空）、HTTP CONNECT（如 `http://127.0.0.1:8080`）或代理解析域名的 SOCKS5（如 `socks5h://127.0.0.1:1080`）。支持域名和 IPv4。直连会跳过环境代理，设备 VPN 仍可能影响流量。代理失败时不会改用直连。
- 认证在独立的密码框中填写 `用户名:密码`。仅在协议、主机和端口均与已保存地址一致时，留空才会沿用认证。变更地址会清空刚输入的认证，保存新地址后原认证失效。HTTP Basic 和 SOCKS5 认证在到达代理前可能以明文传输，请仅使用可信代理。
- Grok API 模式仅访问 `https://api.grok.com/v1/` 下的 `models`、`responses`、`files` 和 `files/{id}`。验证 TLS 证书和主机名，禁止自动重定向。聊天请求设置 `store=false`，服务商的数据处理仍以其官方政策为准。
- API Key 与代理认证分别按账号保护。Android 使用 Android Keystore 的 AES-GCM，Windows 使用当前用户的 DPAPI。账号名称、代理地址与历史存储于本地 SQLite，**聊天内容未加密**。Android 放在应用私有的 noBackupFilesDir，Windows 放在 `%LOCALAPPDATA%\MyGrokNative\chat.db`。
- 只将完整成功的一问一答写入历史。停止、断线或响应不完整时保留输入，停止本地请求无法撤销已发生的 API 用量。
- 历史列表每页 50 条，每次最多加载 50 轮、2 MiB，可逐页查看更早消息并回到最新。发送时最多带最近 20 轮、256 KiB 的完整上下文。单次输入上限 64 KiB，回答上限 1 MiB。这些限制按 UTF-8 字节数计算。

## 查看本机用量

Android 点顶部账号名称，再点「用量统计」。Windows 点账号旁的「用量…」或按 `Ctrl+U`，可以选中文字复制。默认显示当前账号近 7 天的合计，支持今天、近 7 天、近 30 天和全部，可按模型或日期分页查看。最近天数含今天，日期按回复保存时设备的本地日历记录。

- **统计范围**。从 0.11.0 起，只统计本机成功保存的新回复。按发起请求时使用的模型 ID 归类。重新生成成功算一次，分支复制的历史不重复计入。不会回填升级前的对话，也不会累加导入的历史。
- **如何读数**。总量优先取服务端返回的 `total_tokens`，缺少时仅在输入和输出都已知的情况下相加。输入、输出和总量分别累计，未返回的项目显示为「—」，覆盖不全的标记「部分」。停止、断线或失败的请求仍可能产生费用。统计不估算费用，实际用量和费用请查官方账单。
- **隐私和清除**。统计表只保存账号 ID、日期、模型和汇总数字，保存在本机，不随备份迁移。删除消息、删除对话或退出账号保留统计。删除账号会同步清除。选择有记录的时段后可单独清空该账号全部时段的统计，需要再次确认。清空不影响对话、单条消息中的用量或官方账单。

## 对话文件夹与批量整理

- Android 打开「历史」，点击「全部」可切换文件夹。点「批量整理」后选中对话，点「移动到…」可移入已有文件夹、新建并移入，或移回「未分类」。选择具体文件夹后可以重命名或删除。
- Windows 在左栏搜索框下方切换文件夹。点「整理…」可直接新建文件夹，也可单击多选当前页的对话再移动。重命名和删除针对左栏选中的文件夹。
- 每个账号分别记住筛选范围。新对话首次发送成功时归入选中的文件夹，在「全部」或「未分类」下新建的对话都归到「未分类」。切换筛选不会移动当前打开的对话。编辑或重新生成创建的分支跟随原对话。
- 每个账号最多 128 个文件夹，每次最多选择本页的 50 条对话。批量移动使用同一笔事务，任何一项失败都会回滚。**删除文件夹会保留对话和草稿**。文件夹名称只用于本地整理，不随聊天请求发送。
- JSON 账号备份包括空文件夹和对话归属，不受筛选限制。单对话备份只包含该对话所属的文件夹。旧版 ZIP 支持读取 RikkaHub 的 `conversation_folder` 和 `folder_id`，不同助手的同名文件夹自动编号。未关联到有效文件夹的对话归入「未分类」。旧版本客户端可能无法读取包含文件夹的新备份。

## 收藏、目录和阅读

- **收藏提问或回复**。Android 点回复下的「更多」，Windows 先选择轮次再点「更多…」。可以分别收藏提问和回复，也可以在同一处取消。收藏始终显示当前选择的版本，删除原消息时一并移除。创建分支不会重复收藏。
- **打开收藏**。Android 点「历史 → 消息收藏」，Windows 点左栏「消息收藏」或按 `Ctrl+B`。列表包含当前账号所有文件夹的收藏，最近收藏排在前面。选择条目即可跳到原对话。切换对话前请留意未发送的附件，文字草稿会自动保存。
- **浏览长对话**。Android 点「对话设置 → 对话目录」，Windows 点标题旁的「目录」或按 `Ctrl+J`。按最新提问在前的顺序分页，每页最多 30 条摘要。定位后点「回到最新」返回末页。Android 的「本页底部」只在当前页内滚动。
- **跟随回复**。在新对话的「默认设置」中设置此账号的自动跟随偏好。生成过程中可随时点「暂停跟随」或「继续跟随」。Android 拖动消息、Windows 向上滚动或选中文字时会暂停跟随，生成仍继续。Markdown 排版完成后文字位置可能略有变化。
- 账号备份包含自动跟随偏好，单对话及账号备份都保留消息收藏。导入会按备份中的消息顺序重新建立收藏，原收藏时间不保留。旧版 ZIP 按会话与消息节点恢复可配对的收藏。旧客户端可能无法读取包含这些字段的新版备份。

## 查找和处理消息

- Android 打开「对话设置 → 查找当前对话」。Windows 点标题旁的「查找」或按 `Ctrl+F`。查找会跨页检查当前选中的问答原文，从最近一轮开始，每轮只显示一次，英文字母忽略大小写。用「更早」或「较新」切换结果，Windows 也可按 `F3` 或 `Shift+F3`。「回到最新」结束查找。普通发送仍接在最新一轮后。
- Android 在回答下点「更多」，Windows 在输入框上方选择轮次后点「更多…」。可复制提问，或把提问、回复作为 Markdown 引用追加到现有草稿。引用不会自动发送，合计超过 64 KiB 时保留原草稿。
- 「删除此轮」需要确认，会从本机删除这轮问答、所有候选版本和该轮恢复的附件。其他轮次、独立分支、现有草稿和已导出的文件保留。标题可能含有首条提问的文字，如有需要可单独改名。删完最后一轮仍保留对话及设置。分支编辑期间请先完成或取消编辑，再删除对应轮次。
- Android 在回答下点「复制代码」，Windows 从「更多…」选择代码块。只复制代码正文，省去围栏和语言标签。每条回复最多列出前 64 个非空代码块。行内代码和回退为纯文本的回复可选中文字复制。

## 外观、排版和重试

- Android 点顶部账号名，再点「外观与快捷开场」。Windows 点左栏「偏好…」或按 `Ctrl+,`。每个账号单独保存设置，保存前可以预览。
- 主题可选跟随系统、浅色或深色。Android 应用于整个应用，Windows 应用于聊天阅读区，其他控件使用系统配色，系统高对比度优先。消息字号可选 90%、100%、115%、130%，可开启宽松行距。历史消息和正在生成的回复使用相同的阅读设置。
- 三个开场都可编辑。名称不能重复，每个名称最多 48 个 UTF-8 字节，内容最多 4096 字节。还原前会要求确认，现有草稿会保留。开场明文保存在本机，随账号备份迁移，不写入单对话备份。请勿填写密钥。导入后请核对内容再发送。旧版客户端可能无法读取含自定义偏好的备份。
- 网络超时、连接中断、部分服务端临时错误或回复传输中断时，可选择手动重试。不会自动重发。**上一次请求可能已经计费**，重新发送可能再次计费，附件也需要重新确认。重试使用选取时读入的附件内容。如需发送更新后的文件，请移除后重新选择。主动停止、凭据错误和证书验证失败不会触发重试提示。

## 草稿与快捷开场

- 新对话默认可以选择「讲解一个概念」「润色文字」或「制定计划」。选择后只会填入输入框，补充内容再点发送。已有输入或附件时不会覆盖。
- 每个账号的空白新对话有一个草稿位，每条已有对话也有自己的草稿。停笔约半秒后自动保存，切换前会等待保存完成。重新打开对应账号或对话即可接着写。账号列表和历史列表会提示哪些地方有草稿。
- 编辑旧提问时，分支草稿和原来的输入分开保存。取消分支会还原原输入，分支发送成功后回到原对话也能找到原输入。普通发送成功后清除对应草稿，失败和停止时保留文字。
- **文字草稿明文保存在本机 SQLite**，不会进入历史搜索、JSON 备份或 Markdown。切换后请重新选择附件和工具。退出账号保留本地数据，删除对话或账号会同时删除对应草稿。官网记录的提问和回复可分别清空。两个输入都为空时删除整份草稿。

设计参考了 RikkaHub 3.4.1 的 [ChatVM](https://github.com/rikkahub/rikkahub/blob/3.4.1/app/src/main/java/me/rerere/rikkahub/ui/pages/chat/ChatVM.kt) 和 [ChatDraftStore](https://github.com/rikkahub/rikkahub/blob/3.4.1/app/src/main/java/me/rerere/rikkahub/data/files/ChatDraftStore.kt)。快捷开场沿用旧版 My Grok 的三项操作，双端共用 [C++ 实现](core/drafts.cpp)。

## 系统提示词与历史轮数

- 打开空白对话，点「默认设置」即可修改当前账号的新对话默认值。首次发送成功后，对话会保留当时的设置。修改账号默认值不影响旧对话。
- 要单独修改已有对话，Android 点「对话设置」中的「系统提示词与历史」，Windows 点「上下文设置」。下一条消息起生效，编辑或重新生成产生的分支沿用原对话的设置。
- 系统提示词最多 8192 个 UTF-8 字节。启用后，每次请求会通过 Responses API 的 `instructions` 字段发送。默认携带最近 20 轮完整问答，可调为 0 到 20 轮，仍受 256 KiB 限制。设为 0 会保留本地记录，只发送本次问题、已启用的提示词和所选附件及工具。
- 提示词明文存于本机，也会进入 JSON 备份，请勿填写密钥。单独导出对话时只带该对话的设置。Markdown 不额外写入提示词。导入后，历史轮数直接恢复，非空提示词默认停用。看到「提示词待确认」时，请检查全文后保存，或清空再保存。账号默认值和每个对话分别确认。

## 对话与模型

- Android 点击顶部的模型名称，Windows 使用聊天窗口上方的模型输入框。可以刷新列表、搜索、输入模型 ID、收藏或取消收藏。每个账号单独保存收藏。空白对话中切换会修改此账号的默认模型，已保存的会话只改自身模型。刷新会请求当前账号的模型目录。
- Android 在每条回复下操作。Windows 先在输入区上方选择轮次，再点击「编辑」「重新生成」或「复制」。编辑和重新生成会带上所选问题之前的上下文。收到完整回复后，历史列表会多出一个独立分支，原对话保留。重新生成会发起新的计费请求。
- 使用 MD4C 解析 Markdown 标题、引用、嵌套列表、任务列表、表格、粗斜体、删除线和代码，常用编程关键字带高亮。链接仅显示，远程图片不自动加载，HTML 不执行。流式输出先显示原文，结束后应用样式。超长或样式极多的回复回退至纯文本。复制、历史存储和后续请求都保留原文。
- 在历史中按标题、问题或回答查找，搜索覆盖当前账号选中的文件夹范围，切回「全部」即可跨文件夹查找。Android 点「对话设置」可改名，Windows 在顶部编辑标题后点「改标题」。可从 Android「对话设置」或 Windows 左侧「置顶对话」固定常用会话。历史列表和搜索结果都优先显示置顶项。

## 阅读表格和代码

- **Android** 在回复里横向滑动宽表格。长表每页显示 10 行并重复表头。代码块默认横向滚动，点「自动换行」可切换。单行超过 512 个 UTF-16 单元时自动换行，长代码按 60 行或约 8192 个 UTF-16 单元分页。点「复制整块」会复制所有页的代码正文，保留缩进和空行。
- **Windows** 在聊天窗口选择对应轮次，点「更多…」打开「查看表格」或「阅读代码」。拖动表头分隔线调整列宽，选中行可在下方阅读完整字段。代码窗口可切换自动换行，支持选中复制和整块复制。
- **复制表格** 包含表头和全部数据行。复制的是制表符分隔的显示文本，单元格内的换行和制表符替换为空格。以 `=`、`+`、`-` 或 `@` 开头的内容会加单引号，降低粘贴到电子表格时被当作公式的风险。保留原始 Markdown 请使用整条回复的「复制」。
- 表格保留文字、链接地址和列对齐信息，不在单元格中显示富文本样式。单条回复最多渲染 16 张表、合计 512 个单元格，单表最多 16 列，单元格最多 4096 个 UTF-8 字节。超限时整条回复回退到原文。代码高亮达到上限后保留代码正文和复制操作。排版信息不写入备份，也不会发送给模型。

## 附件、工具与语音

### 发送前核对图片

- **Android** 点「预览 · 文件名」打开 JPEG、PNG 或 WebP。可双击、双指缩放或拖动，点「关闭预览」保留附件，点「移除附件」取消选择。其他文件点名称旁的 × 移除。
- **Windows** 再点「附件」打开管理菜单，选择「预览」查看 JPEG 或 PNG，也可单独移除文件。Windows 仍可发送 WebP，暂不提供 WebP 预览。
- **已恢复的原件** 在 Android 消息附件旁点「预览」，Windows 在「版本/附件」菜单中选择对应图片。只有名称的附件无法预览。预览不会另存、上传、改变原图或访问 Markdown 中的远程地址。
- 按需在后台解码一张静态预览图，最长边最多 1280 像素。超过 2400 万像素或单边超过 16384 像素时跳过预览。预览限制不改变发送的文件大小上限。

### 选择和发送

- 在输入框附近点「附件」选择文件，发送前确认文件名。两端都使用选取时读入的内容，原文件后续变更不会改变本次发送。每条消息最多 4 个文件，合计 8 MiB。空白提问默认发送「请分析所附内容。」
- [JPEG、PNG 和 WebP](https://docs.grok.com/developers/model-capabilities/images/understanding) 随当前请求发送。UTF-8 文本（如 TXT、Markdown、CSV、JSON、日志或常见源代码）连同文件名作为输入发送，单个最多 256 KiB。请先检查文件中的隐私信息。
- [PDF、DOCX、XLSX 和 PPTX](https://docs.grok.com/developers/model-capabilities/files/chat-with-files) 使用通用文件名上传到 [Files API](https://docs.grok.com/developers/files/managing-files)。客户端请求一小时有效期，服务端确认有效期后才发送问题。请求结束、失败或取消后，客户端会通过原账号及代理尝试删除已取得 ID 的文件。中断、断网或服务异常可能使文件残留，可在[官方文件管理](https://console.x.ai/team/default/files)核对。
- 新发送的附件只记录名称，不保存原文。后续轮次只携带文本问答，重新分析文件需要再次选择。回答可能引用文件内容，也会随历史保存和导出。
- 「联网与工具」可逐条开启[网页搜索](https://docs.grok.com/developers/tools/web-search)、[X 搜索](https://docs.grok.com/developers/tools/x-search)和[代码解释器](https://docs.grok.com/developers/tools/code-execution)。工具在服务端执行，可能额外计费。发送成功后开关复位。模型和账号权限决定实际可用性。回答下方显示服务返回的用量和最多 16 条 HTTPS 来源，Android 点摘要展开。
- 「听写」只将识别结果填入草稿。Android 在回答下点「朗读」，Windows 选择轮次后点「朗读」。由系统语音服务处理，可能需要语音包及麦克风权限。系统服务可能联网，网络设置独立于聊天代理。Windows 听写最长 60 秒。

## 导出 Markdown

Android 打开「对话设置」，Windows 点「导出…」，选择 Markdown 明文。导出包含当前对话标题和所有轮次当前选中的问答原文，即使正在浏览较早的页面也会导出整篇。最多 16 MiB，不额外写入账号配置、附件名、用量或来源列表。导出文件可能包含敏感内容和外部链接，请用可信阅读器打开。恢复聊天请使用下面的 JSON 备份。

## 在 Android 与 Windows 间迁移

Android 打开顶部账号菜单，可导出全部账号或当前账号，在「对话设置」中可以单独导出此对话。Windows 点「导出…」后选择范围。完整备份导入会追加新账号，重名会自动编号，原数据保留。导入失败会回滚。检查代理地址后再填写密钥。

- **可选密码保护**。输入两次相同密码导出加密 JSON。建议使用密码管理器生成的长随机密码，密码不可找回。密码为 12 至 256 个 UTF-8 字节，不能换行。两端使用 Mbed TLS 的 PBKDF2-HMAC-SHA256（600,000 次迭代，随机 16 字节盐）和 AES-256-GCM（随机 12 字节 nonce、16 字节认证标签）。解密并验证完整性后才导入。
- **密码留空时文件为明文**。原生备份包含选中范围内的账号名称、代理地址、模型、文件夹、提示词、历史轮数、收藏、置顶状态、文本对话（包括未选中的候选版本）以及对应的附件名、工具选择、来源和用量。两种格式都排除 API Key 和代理认证。支持读取首版 Native JSON。单个备份最多 16 MiB、256 个账号，密文编码也计入上限。超限时可以分账号、分对话导出。
### 从旧版 My Grok 3.4.1 迁移

1. 在旧版导出 ZIP，勾选数据库。如果需要取回原件，同时勾选文件。保留原始 ZIP 以便核对。
2. 在新版点「导入备份」，旧版 ZIP 密码留空。默认只恢复可配对的问答、可用的候选版本、节点收藏、置顶状态和支持的附件名称。需要原件时勾选「恢复附件原件」。导入后核对汇总，包括跳过的消息与仅保留名称的附件。
3. 打开新建的「旧版 My Grok」账号，离线即可查阅。Android 在消息下方切换版本或点「另存附件」。Windows 先选轮次，再点「版本/附件」。提问和回复各自切换，选择保存在本地，也用于搜索、后续上下文和 Markdown 导出。切换不会重新生成后续回答，另存文件不会自动打开或上传。
4. 如果要继续聊天，核对账号并补填 API Key。默认模型为 `grok-4.7`。如需再次分析旧附件，请先另存，再从输入框手动选择。

**隐私与限制**

- 仅在内存读取根目录的 `rikka_hub.db` 和消息明确引用的 `upload/` 顶层文件。不会恢复设置、凭据、旧代理、工具输出、独立推理字段或技能，也不访问原设备路径和外部 URL。仅支持完整问答，每侧最多 256 个版本，原选中项没有可迁移内容时使用第一个可用版本。仅附件消息显示为「［仅附件］」。
- ZIP 上限 16 MiB，数据库解压后最多 32 MiB。非空独立 WAL 需要在旧版重新导出。每个版本支持最多 32 个附件。可恢复常见图片、音视频、PDF、Office Open XML、文本和部分源码文件。未收录的扩展名、无效引用或缺失文件可能被跳过或只保留名称。支持的扩展名见 [versions.cpp](core/versions.cpp)，文件内容仍需自行确认来源可信。
- **恢复的原件明文保存在本地 SQLite**，删除对应对话时一并删除该对话的副本。导出原件必须勾选包含附件并设置密码。另一台设备导入加密备份时也要勾选恢复原件。默认导出、明文 JSON 和 Markdown 都不附带原件。每次恢复或导出的原件合计最多 8 MiB，单次备份仍受 16 MiB 上限约束。超出容量时请分对话导出，或只迁移文字和名称。

## 源码与验证

| 路径 | 责任 |
| --- | --- |
| [core](core) | SQLite 事务、账号和模型绑定、代理、HTTPS、SSE、取消、备份格式 |
| [android](android) | Compose 界面、JNI、系统密钥服务和文档选择器 |
| [cli](cli) | Linux 入口、环境变量、交互与文件权限 |
| [core/config.cpp](core/config.cpp) | 配置快照、三方合并与本机恢复 |
| [core/webdav.cpp](core/webdav.cpp) | 受限 HTTPS 请求、条件写入 |
| [core/dav_history.cpp](core/dav_history.cpp) | 独立文字历史同步及分支合并 |
| [windows](windows) | 原生窗口、工作线程、DPAPI、文件选择器和临时文件替换 |
| [tests](tests) | 模拟传输、分片 UTF-8、账号隔离、代理变更、中断与导入回滚 |
| [tools/sources.py](tools/sources.py) | 下载并校验固定版本的 C/C++ 上游源码与许可 |
| [android-apk-release.yml](.github/workflows/android-apk-release.yml) | ARM64 正式签名、证书校验与标签发布 |
| [build.yml](.github/workflows/build.yml) | GitHub 托管运行器上的构建、测试和制品收集 |

在 GitHub 上 fork 后启用 Actions，选择 **Build and test → Run workflow**。推送到 main 或提交 PR 也会触发。无需配置真实 API Key、签名凭据或自托管运行器。只使用 GitHub Actions 进行构建和测试。

### Android 正式签名

在仓库 Actions Secrets 中配置 `KEY_JKS`（Base64 编码的密钥库）、`ANDROID_STORE_PASSWORD` 和 `ANDROID_KEY_PASSWORD`。用仓库变量 `ALIAS` 指定别名，也兼容同名 Secret。可设置变量 `ANDROID_CERT_SHA256` 固定签名证书指纹。请在仓库之外安全备份原密钥库和密码。

在 main 上手动运行 **Android APK Release** 生成 `release-apk`，勾选 `check_only` 只核对未签名包。构建和签名使用独立运行器，签名步骤通过 Android SDK 的 apksigner 读取临时密钥库，验证 v2、v3、证书指纹和 16 KiB 对齐。下载包内的 `certificate-sha256.txt` 标识签名身份，`my-grok-native.apk.sha256` 用于核对该次 APK。不要安装中间制品 `unsigned-input`。只有推送与应用版本匹配的 `v*.*.*` 标签才会创建 GitHub Release。

### 持续集成测试

Linux 使用 AddressSanitizer 与 UndefinedBehaviorSanitizer 检查共享代码。测试覆盖本机模型回环 HTTP、流式分片与取消、官网快捷入口、官网模式离线保存、导入导出和禁止网络请求、账号切换与恢复、连接测试不写入配置、代理认证隔离、用量分组与日期边界、分支和导入去重、基于旧版表结构生成的 SQLite ZIP 样本、候选版本切换、附件原件恢复、加密往返、错误密码回滚、会话隔离、Markdown 渲染和模拟的附件提交、删除、工具与引用。Windows 运行同一套核心用例，并验证选取后原文件删除时的图片预览、Win32 窗口、Unicode、代理认证的保存与清除和 DPAPI。Android 分别构建 ARM64 与 x86_64，使用托管模拟器验证 Compose 录入、JNI、Keystore、模型切换、收藏、工具开关、图片预览与移除、无效附件拒绝、版本切换与导入导出。测试不会登录真实账号或产生推理费用，无法替代真实 API、代理和物理设备验收。

### 如何核对开源依赖

三端下载包都附带 `sbom.cdx.json`，记录应用和依赖版本、哈希、许可与源码地址。Windows 包另附 `windows-imports.txt`，列出可执行文件静态导入的系统 DLL。构建使用固定版本的 [LLVM-MinGW](tools/windows.ps1)，C/C++ 第三方库均从校验过的上游源码编译。

Android 业务核心及第三方 C/C++ 依赖静态合入 libclient.so。Compose 另按库名加载 [AndroidX Graphics Path 的开源 JNI 组件](https://github.com/androidx/androidx/tree/androidx-main/graphics/graphics-path/src/main/cpp)。CI 核对它与锁定的 graphics-path 1.0.1 AAR 是否逐字节一致，并用 readelf 检查两个 ARM64 库的系统依赖，拒绝额外的原生库。Android 界面使用上游发布的 AAR 和 JAR。[运行依赖清单](tools/android-runtime.lock) 锁定直接和传递依赖的版本及 SHA-256。[打包检查](tools/sbom.py) 读取 Maven 许可与对应源码包，并核对 [源码包 SHA-256](tools/android-sources.lock)。Maven Central 限流时尝试 Google 托管的镜像，仍校验同一组哈希。对于已经并入主库的 AndroidX 兼容包，还会检查无实现代码并关联同版本主库。检查不等同于从源码复现所有 Maven 二进制，也不涵盖操作系统、系统语音服务或远端模型。

### 依赖来源

| 组件 | 许可 | 用途 |
| --- | --- | --- |
| [SQLite 3.55.0](https://sqlite.org/src/) | Public domain | 本地数据库 |
| [nlohmann/json 3.12.0](https://github.com/nlohmann/json/tree/v3.12.0) | MIT | JSON 解析与序列化 |
| [curl 8.24.0](https://github.com/curl/curl/tree/curl-8_24_0) | curl | 共享 HTTP、代理及流式传输 |
| [Mbed TLS 3.6.8](https://github.com/Mbed-TLS/mbedtls/tree/mbedtls-3.6.8) | Apache-2.0 或 GPL-2.0-or-later | 双端备份加密、Android TLS（系统根证书） |
| [miniz 3.1.2](https://github.com/richgel999/miniz/tree/3.1.2) | MIT | 在内存中读取旧版 ZIP 数据库 |
| [MD4C 0.6.0](https://github.com/mity/md4c/tree/v0.6.0) | MIT | 原生 Markdown 解析和字符实体解码 |
| [AndroidX](https://android.googlesource.com/platform/frameworks/support/)、[Kotlin](https://github.com/JetBrains/kotlin)、[kotlinx.coroutines](https://github.com/Kotlin/kotlinx.coroutines) | Apache-2.0 | Android 界面与生命周期 |

各 Android 依赖版本见 [Gradle 配置](android/app/build.gradle.kts)。图片显示使用 Android BitmapFactory 和 Windows Imaging Component 的系统 JPEG、PNG 解码器。Windows 还使用系统提供的 Schannel、DPAPI、Win32、SAPI 和通用对话框。这些属于平台接口，受 Windows 自身许可约束。项目不附带第三方闭源网络 SDK。

## 配置迁移与 WebDAV

在 Android 账号与备份中选择「仅导出配置」或「WebDAV 同步」。Windows 使用左下角「导出 → 仅配置」或「WebDAV」。Linux 使用 `mygrok config config.json`、`mygrok import config.json`。完整备份仍会追加账号。配置文件按稳定 ID 合并，重复导入不会复制账号，名称相同但 ID 不同需要先重命名。

1. 在可信 WebDAV 服务预先创建目录，填写完整 HTTPS 文件地址，例如 `https://cloud.example.org/dav/mygrok.json`。支持 Basic 认证和匿名访问，不跟随重定向。服务端须支持条件 PUT 和强 ETag。
2. 各设备设置相同的独立加密密码（12 至 256 个 UTF-8 字节），妥善保管。可选记住密码，由 DPAPI 或 Android Keystore 保护，仅相同地址和用户名能复用。清除登录设置不会删除云端文件。
3. 测试连接后双向同步。若返回 404，请先确认父目录，首次上传按 If-None-Match 新建。配置用 AES-256-GCM 加密，现有文件按 If-Match 更新。同步包括账号类型、名称、默认模型、代理地址、偏好、提示词、跟随设置及收藏，不上传聊天内容、附件、API Key、OAuth 令牌和代理密码。
4. 每个账号对比上次共同版本。两端同时修改同一账号时默认停止。选择上传以本机优先，下载以远端优先，或保留两份并重新登录新账号。独有账号不随另一端删除，仍保留在云端的账号会在下次同步时重新导入。变更已登录账号的代理前需本机确认修改或退出。导入的新提示词需要核对后启用。
5. 上次本机配置可恢复，新增账号与对话仍保留。远端并发修改时本机事务回滚。网络断开或取消时，服务器可能已完成写入，重新同步确认状态。

Linux 通过 MYGROK_DAV_URL、MYGROK_DAV_USER、MYGROK_DAV_PASSWORD 和 MYGROK_SYNC_PASSWORD 配置。私有 CA 可用 CURL_CA_BUNDLE 指向可信根证书文件。不要把密码写进命令历史。使用 `mygrok dav check`、`mygrok dav sync`、`mygrok dav push`、`mygrok dav pull`、`mygrok dav both` 和 `mygrok dav undo`。完整备份仍可用来迁移附件、候选版本和聊天记录。

### 可选文字历史同步

先在各设备同步账号配置，选中同一个账号。Android 点「单独同步当前账号文字历史」，Windows 点「文字历史」，Linux 用 `mygrok dav history --confirm`。每次都要主动确认。此操作单独加密当前账号的对话标题、模型和当前选中的文字问答，使用配置地址加 `.history-账号ID.json` 的独立文件。文件上限为 16 MiB，最多一万条对话。不会上传原件、凭据、草稿或系统提示词。问答本身可能含敏感内容，请确认所有对话均适合上传。

同步会在相同前缀后追加新问答。两端出现分歧或本机有未发送草稿时会保留分支。不会同步删除，本机删除过的对话可能重新出现。标题和模型随新对话导入，已有对话保留本机标题和模型。跨设备同步不等于从模型服务商直接获取历史。
