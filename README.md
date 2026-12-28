# My Grok Native

[![GitHub Actions](https://github.com/forever-zephyr/my-grok-native/actions/workflows/build.yml/badge.svg)](https://github.com/forever-zephyr/my-grok-native/actions/workflows/build.yml)

My Grok 的独立轻量版，使用 C++17 共享聊天、账号、网络和存储逻辑。Android 使用 Kotlin、Jetpack Compose 与 Material 3 Expressive。Windows 使用原生 Win32 Unicode 控件。无需本地后台服务、WebView 或 Electron。

这是独立开发的第三方客户端，沿用 My Grok / [RikkaHub 3.4.1](https://github.com/rikkahub/rikkahub/tree/3.4.1) 的 [AGPL-3.0](LICENSE) 开源许可。与 Grok 官方无隶属关系。

## 下载与第一次使用

1. 打开 [Actions](https://github.com/forever-zephyr/my-grok-native/actions/workflows/build.yml)，登录 GitHub 后选择主分支最近一次全部通过的运行，在 Artifacts 中下载对应压缩包。
2. Windows 10/11 x64 解压后运行 `MyGrok.exe`。Android 8.0 及以上的 ARM64 手机安装压缩包内的 APK。应用 ID 为 `dev.mygrok.nativeapp`，可与旧版共存。
3. 点击「添加账号」，输入名称和个人 [Grok API Key](https://console.x.ai/team/default/api-keys)。先用默认模型 `grok-4.7`，或填写账号可用的模型 ID。保存后可在编辑页按已保存的配置获取模型列表。
4. 切换账号时，列表只显示当前账号的对话。新建对话使用该账号的默认模型，旧对话保留原模型，也能单独切换。Windows 支持 `Ctrl+Enter` 发送、`Ctrl+N` 新建对话。
5. 「退出账号」清除本机保存的密钥和代理认证，保留历史。「删除账号」同时删除该账号的本地对话。需要在服务端撤销密钥时，请到官方控制台操作。

**API 独立计费**。当前版本使用[官方 API](https://docs.grok.com/developers/quickstart)，尚未接入个人订阅 OAuth、GitHub 登录或网页会话。0.10.0 支持阅读主题、可编辑快捷开场、手动重试、消息收藏、对话目录、流式滚动控制、对话内查找、引用、按轮删除、代码块复制、文件夹和批量移动、本地文字草稿、按账号和对话设置上下文、旧版候选消息与附件迁移、图片、文档、指定的服务端工具和系统语音。暂不支持其他模型提供商。

Actions 提供测试构建。Windows 程序未做代码签名。Android 使用运行器生成的临时测试签名，不同构建可能无法直接覆盖安装，升级前请先导出备份。请勿将测试构建当作正式签名版本分发。

## 代理与存储

- 每个账号可分别选择直连（留空）、HTTP CONNECT（如 `http://127.0.0.1:8080`）或代理解析域名的 SOCKS5（如 `socks5h://127.0.0.1:1080`）。支持域名和 IPv4。直连会跳过环境代理，设备 VPN 仍可能影响流量。代理失败时不会改用直连。
- 认证在独立的密码框中填写 `用户名:密码`。留空沿用同一代理的认证。变更代理地址会清除旧认证。HTTP Basic 和 SOCKS5 认证在到达代理前可能以明文传输，请仅使用可信代理。
- 核心仅访问 `https://api.grok.com/v1/` 下的 `models`、`responses`、`files` 和 `files/{id}`。验证 TLS 证书和主机名，禁止自动重定向。聊天请求设置 `store=false`，服务商的数据处理仍以其官方政策为准。
- API Key 与代理认证分别按账号保护。Android 使用 Android Keystore 的 AES-GCM，Windows 使用当前用户的 DPAPI。账号名称、代理地址与历史存储于本地 SQLite，**聊天内容未加密**。Android 放在应用私有的 noBackupFilesDir，Windows 放在 `%LOCALAPPDATA%\MyGrokNative\chat.db`。
- 只将完整成功的一问一答写入历史。停止、断线或响应不完整时保留输入，停止本地请求无法撤销已发生的 API 用量。
- 历史列表每页 50 条，每次最多加载 50 轮、2 MiB，可逐页查看更早消息并回到最新。发送时最多带最近 20 轮、256 KiB 的完整上下文。单次输入上限 64 KiB，回答上限 1 MiB。这些限制按 UTF-8 字节数计算。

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
- 网络超时、连接中断、部分服务端临时错误或回复传输中断时，可选择手动重试。不会自动重发。**上一次请求可能已经计费**，重新发送可能再次计费，附件也需要重新确认。Windows 重试时重新读取所选路径的文件。主动停止、凭据错误和证书验证失败不会触发重试提示。

## 草稿与快捷开场

- 新对话默认可以选择「讲解一个概念」「润色文字」或「制定计划」。选择后只会填入输入框，补充内容再点发送。已有输入或附件时不会覆盖。
- 每个账号的空白新对话有一个草稿位，每条已有对话也有自己的草稿。停笔约半秒后自动保存，切换前会等待保存完成。重新打开对应账号或对话即可接着写。账号列表和历史列表会提示哪些地方有草稿。
- 编辑旧提问时，分支草稿和原来的输入分开保存。取消分支会还原原输入，分支发送成功后回到原对话也能找到原输入。普通发送成功后清除对应草稿，失败和停止时保留文字。
- **文字草稿明文保存在本机 SQLite**，不会进入历史搜索、JSON 备份或 Markdown。切换后请重新选择附件和工具。退出账号保留本地数据，删除对话或账号会同时删除对应草稿。清空普通输入框即可删除该草稿。

设计参考了 RikkaHub 3.4.1 的 [ChatVM](https://github.com/rikkahub/rikkahub/blob/3.4.1/app/src/main/java/me/rerere/rikkahub/ui/pages/chat/ChatVM.kt) 和 [ChatDraftStore](https://github.com/rikkahub/rikkahub/blob/3.4.1/app/src/main/java/me/rerere/rikkahub/data/files/ChatDraftStore.kt)。快捷开场沿用旧版 My Grok 的三项操作，双端共用 [C++ 实现](core/drafts.cpp)。

## 系统提示词与历史轮数

- 打开空白对话，点「默认设置」即可修改当前账号的新对话默认值。首次发送成功后，对话会保留当时的设置。修改账号默认值不影响旧对话。
- 要单独修改已有对话，Android 点「对话设置」中的「系统提示词与历史」，Windows 点「上下文设置」。下一条消息起生效，编辑或重新生成产生的分支沿用原对话的设置。
- 系统提示词最多 8192 个 UTF-8 字节。启用后，每次请求会通过 Responses API 的 `instructions` 字段发送。默认携带最近 20 轮完整问答，可调为 0 到 20 轮，仍受 256 KiB 限制。设为 0 会保留本地记录，只发送本次问题、已启用的提示词和所选附件及工具。
- 提示词明文存于本机，也会进入 JSON 备份，请勿填写密钥。单独导出对话时只带该对话的设置。Markdown 不额外写入提示词。导入后，历史轮数直接恢复，非空提示词默认停用。看到「提示词待确认」时，请检查全文后保存，或清空再保存。账号默认值和每个对话分别确认。

## 对话与模型

- Android 点击顶部的模型名称，Windows 使用聊天窗口上方的模型输入框。可以刷新列表、搜索、输入模型 ID、收藏或取消收藏。每个账号单独保存收藏。空白对话中切换会修改此账号的默认模型，已保存的会话只改自身模型。刷新会请求当前账号的模型目录。
- Android 在每条回复下操作。Windows 先在输入区上方选择轮次，再点击「编辑」「重新生成」或「复制」。编辑和重新生成会带上所选问题之前的上下文。收到完整回复后，历史列表会多出一个独立分支，原对话保留。重新生成会发起新的计费请求。
- 使用 MD4C 解析 Markdown 标题、引用、嵌套列表、任务列表、表格、粗斜体、删除线和代码，常用编程关键字带高亮。表格按行显示，用竖线分隔各列。链接仅显示，远程图片不自动加载，HTML 不执行。流式输出先显示原文，结束后应用样式。超长或样式极多的回复回退至纯文本。复制、历史存储和后续请求都保留原文。
- 在历史中按标题、问题或回答查找，搜索覆盖当前账号选中的文件夹范围，切回「全部」即可跨文件夹查找。Android 点「对话设置」可改名，Windows 在顶部编辑标题后点「改标题」。可从 Android「对话设置」或 Windows 左侧「置顶对话」固定常用会话。历史列表和搜索结果都优先显示置顶项。

## 附件、工具与语音

- 在输入框附近点「附件」选择文件，发送前确认文件名。Android 点已选文件可移除，Windows 再点「附件」管理。每条消息最多 4 个文件，合计 8 MiB。空白提问默认发送「请分析所附内容。」
- [JPEG、PNG 和 WebP](https://docs.grok.com/developers/model-capabilities/images/understanding) 随当前请求发送。UTF-8 文本（如 TXT、Markdown、CSV、JSON、日志或常见源代码）连同文件名作为输入发送，单个最多 256 KiB。请先检查文件中的隐私信息。
- [PDF、DOCX、XLSX 和 PPTX](https://docs.grok.com/developers/model-capabilities/files/chat-with-files) 使用通用文件名上传到 [Files API](https://docs.grok.com/developers/files/managing-files)。客户端请求一小时有效期，服务端确认有效期后才发送问题。请求结束、失败或取消后，客户端会通过原账号及代理尝试删除已取得 ID 的文件。中断、断网或服务异常可能使文件残留，可在[官方文件管理](https://console.x.ai/team/default/files)核对。
- 新发送的附件只记录名称，不保存原文。后续轮次只携带文本问答，重新分析文件需要再次选择。回答可能引用文件内容，也会随历史保存和导出。
- 「联网与工具」可逐条开启[网页搜索](https://docs.grok.com/developers/tools/web-search)、[X 搜索](https://docs.grok.com/developers/tools/x-search)和[代码解释器](https://docs.grok.com/developers/tools/code-execution)。工具在服务端执行，可能额外计费。发送成功后开关复位。模型和账号权限决定实际可用性。回答下方显示服务返回的用量和最多 16 条 HTTPS 来源，Android 点摘要展开。
- 「听写」只将识别结果填入草稿。Android 在回答下点「朗读」，Windows 选择轮次后点「朗读」。由系统语音服务处理，可能需要语音包及麦克风权限。系统服务可能联网，网络设置独立于聊天代理。Windows 听写最长 60 秒。

## 导出 Markdown

Android 打开「对话设置」，Windows 点「导出…」，选择 Markdown 明文。导出包含当前对话标题和所有轮次当前选中的问答原文，即使正在浏览较早的页面也会导出整篇。最多 16 MiB，不额外写入账号配置、附件名、用量或来源列表。导出文件可能包含敏感内容和外部链接，请用可信阅读器打开。恢复聊天请使用下面的 JSON 备份。

## 在 Android 与 Windows 间迁移

Android 打开顶部账号菜单，可导出全部账号或当前账号，在「对话设置」中可以单独导出此对话。Windows 点「导出…」后选择范围。导入始终追加新账号，重名会自动编号，原数据保留。导入失败会回滚。检查代理地址后再填写密钥。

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
| [windows](windows) | 原生窗口、工作线程、DPAPI、文件选择器和临时文件替换 |
| [tests](tests) | 模拟传输、分片 UTF-8、账号隔离、代理变更、中断与导入回滚 |
| [tools/sources.py](tools/sources.py) | 下载并校验固定版本的 C/C++ 上游源码与许可 |
| [build.yml](.github/workflows/build.yml) | GitHub 托管运行器上的构建、测试和制品收集 |

在 GitHub 上 fork 后启用 Actions，选择 **Build and test → Run workflow**。推送到 main 或提交 PR 也会触发。无需配置真实 API Key、签名凭据或自托管运行器。只使用 GitHub Actions 进行构建和测试。

Linux 使用 AddressSanitizer 与 UndefinedBehaviorSanitizer 检查共享代码。测试覆盖基于旧版表结构生成的 SQLite ZIP 样本、候选版本切换、附件原件恢复、加密往返、错误密码回滚、会话隔离、Markdown 渲染和模拟的附件提交、删除、工具与引用。Windows 运行同一套核心用例，并验证 Win32 窗口、Unicode、代理认证的保存与清除和 DPAPI。Android 分别构建 ARM64 与 x86_64，使用托管模拟器验证 Compose 录入、JNI、Keystore、模型切换、收藏、工具开关、无效附件拒绝、版本切换与导入导出。测试不会登录真实账号或产生推理费用，无法替代真实 API、代理和物理设备验收。

### 如何核对开源依赖

两端下载包都附带 `sbom.cdx.json`，记录应用和依赖版本、哈希、许可与源码地址。Windows 包另附 `windows-imports.txt`，列出可执行文件静态导入的系统 DLL。构建使用固定版本的 [LLVM-MinGW](tools/windows.ps1)，C/C++ 第三方库均从校验过的上游源码编译。

Android 使用上游发布的 AAR 和 JAR。[运行依赖清单](tools/android-runtime.lock) 锁定直接和传递依赖的版本及 SHA-256。[打包检查](tools/sbom.py) 读取 Maven 许可与对应源码包。对于已经并入主库的 AndroidX 兼容包，还会检查无实现代码并关联同版本主库。检查不等同于从源码复现所有 Maven 二进制，也不涵盖操作系统、系统语音服务或远端模型。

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

各 Android 依赖版本见 [Gradle 配置](android/app/build.gradle.kts)。Windows 使用系统提供的 Schannel、DPAPI、Win32、SAPI 和通用对话框。这些属于平台接口，受 Windows 自身许可约束。项目不附带第三方闭源网络 SDK。
