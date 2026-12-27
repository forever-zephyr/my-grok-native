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

**API 独立计费**。当前版本使用[官方 API](https://docs.grok.com/developers/quickstart)，尚未接入个人订阅 OAuth、GitHub 登录或网页会话。当前侧重文本对话，未迁移旧版的附件、语音、工具调用和其他模型提供商。

Actions 提供测试构建。Windows 程序未做代码签名。Android 使用运行器生成的临时测试签名，不同构建可能无法直接覆盖安装，升级前请先导出备份。请勿将测试构建当作正式签名版本分发。

## 代理与存储

- 每个账号可分别选择直连（留空）、HTTP CONNECT（如 `http://127.0.0.1:8080`）或代理解析域名的 SOCKS5（如 `socks5h://127.0.0.1:1080`）。支持域名和 IPv4。直连会跳过环境代理，设备 VPN 仍可能影响流量。代理失败时不会改用直连。
- 认证在独立的密码框中填写 `用户名:密码`。留空沿用同一代理的认证。变更代理地址会清除旧认证。HTTP Basic 和 SOCKS5 认证在到达代理前可能以明文传输，请仅使用可信代理。
- 请求仅发送到 `https://api.grok.com/v1/models` 和 `https://api.grok.com/v1/responses`。验证 TLS 证书和主机名，禁止自动重定向。聊天请求设置 `store=false`，服务商的数据处理仍以其官方政策为准。
- API Key 与代理认证分别按账号保护。Android 使用 Android Keystore 的 AES-GCM，Windows 使用当前用户的 DPAPI。账号名称、代理地址与历史存储于本地 SQLite，**聊天内容未加密**。Android 放在应用私有的 noBackupFilesDir，Windows 放在 `%LOCALAPPDATA%\MyGrokNative\chat.db`。
- 只将完整成功的一问一答写入历史。停止、断线或响应不完整时保留输入，停止本地请求无法撤销已发生的 API 用量。
- 历史列表每页 50 条，每次最多加载 50 轮、2 MiB，可逐页查看更早消息并回到最新。发送时最多带最近 20 轮、256 KiB 的完整上下文。单次输入上限 64 KiB，回答上限 1 MiB。这些限制按 UTF-8 字节数计算。

## 对话与模型

- Android 点击顶部的模型名称，Windows 使用聊天窗口上方的模型输入框。可以刷新列表、搜索、输入模型 ID、收藏或取消收藏。每个账号单独保存收藏。空白对话中切换会修改此账号的默认模型，已保存的会话只改自身模型。刷新会请求当前账号的模型目录。
- Android 在每条回复下操作。Windows 先在输入区上方选择轮次，再点击「编辑」「重新生成」或「复制」。编辑和重新生成会带上所选问题之前的上下文。收到完整回复后，历史列表会多出一个独立分支，原对话保留。重新生成会发起新的计费请求。
- 支持 Markdown 标题、引用、无序列表、粗体、行内代码和围栏代码块，常用编程关键字带高亮。流式输出先显示原文，结束后应用样式。超长或样式极多的回复回退至纯文本。复制、历史存储和后续请求都保留原文。
- 在历史中按标题、问题或回答查找，搜索覆盖当前账号的所有对话。Android 点「对话设置」可改名，Windows 在顶部编辑标题后点「改标题」。

## 在 Android 与 Windows 间迁移

Android 打开顶部账号菜单，可导出全部账号或当前账号，在「对话设置」中可以单独导出此对话。Windows 点「导出…」后选择范围。导入始终追加新账号，重名会自动编号，原数据保留。导入失败会回滚。检查代理地址后再填写密钥。

- **可选密码保护**。输入两次相同密码导出加密 JSON。建议使用密码管理器生成的长随机密码，密码不可找回。密码为 12 至 256 个 UTF-8 字节，不能换行。两端使用 Mbed TLS 的 PBKDF2-HMAC-SHA256（600,000 次迭代，随机 16 字节盐）和 AES-256-GCM（随机 12 字节 nonce、16 字节认证标签）。解密并验证完整性后才导入。
- **密码留空时文件为明文**。原生备份包含选中范围内的账号名称、代理地址、模型、收藏和文本对话。两种格式都排除 API Key 和代理认证。支持读取首版 Native JSON。单个备份最多 16 MiB、256 个账号，密文编码也计入上限。超限时可以分账号、分对话导出。
- **从旧版 My Grok 3.4.1 迁移**。在旧版备份时包含数据库，建议不包含附件。使用新客户端的「导入备份」选择 ZIP，密码留空。仅在内存读取根目录的 `rikka_hub.db`，将每个会话当前选中分支中的完整文本问答导入新的「旧版 My Grok」账号，默认模型为 `grok-4.7`。不会加载设置、凭据、旧代理、附件、工具输出、独立推理字段或未选中的候选消息。ZIP 上限 16 MiB，解压后的数据库上限 32 MiB。含非空独立 WAL 的旧快照需要在旧版重新导出。保留原始备份以便核对。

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

Linux 使用 AddressSanitizer 与 UndefinedBehaviorSanitizer 检查共享代码。测试覆盖基于旧版表结构生成的 SQLite ZIP 样本、加密往返、错误密码回滚和会话隔离。Windows 运行同一套核心用例，并验证 Win32 窗口、Unicode 和 DPAPI。Android 分别构建 ARM64 与 x86_64，使用托管模拟器验证 Compose 录入、JNI、Keystore、模型切换、收藏与导入导出。测试不会登录真实账号或产生推理费用，无法替代真实 API、代理和物理设备验收。

### 依赖来源

| 组件 | 许可 | 用途 |
| --- | --- | --- |
| [SQLite 3.55.0](https://sqlite.org/src/) | Public domain | 本地数据库 |
| [nlohmann/json 3.12.0](https://github.com/nlohmann/json/tree/v3.12.0) | MIT | JSON 解析与序列化 |
| [curl 8.24.0](https://github.com/curl/curl/tree/curl-8_24_0) | curl | 共享 HTTP、代理及流式传输 |
| [Mbed TLS 3.6.8](https://github.com/Mbed-TLS/mbedtls/tree/mbedtls-3.6.8) | Apache-2.0 或 GPL-2.0-or-later | 双端备份加密、Android TLS（系统根证书） |
| [miniz 3.1.2](https://github.com/richgel999/miniz/tree/3.1.2) | MIT | 在内存中读取旧版 ZIP 数据库 |
| [AndroidX](https://android.googlesource.com/platform/frameworks/support/)、[Kotlin](https://github.com/JetBrains/kotlin)、[kotlinx.coroutines](https://github.com/Kotlin/kotlinx.coroutines) | Apache-2.0 | Android 界面与生命周期 |

各 Android 依赖版本见 [Gradle 配置](android/app/build.gradle.kts)。Windows 使用系统提供的 Schannel、DPAPI、Win32 和通用对话框。这些属于平台接口，受 Windows 自身许可约束。项目不附带第三方闭源网络 SDK。
