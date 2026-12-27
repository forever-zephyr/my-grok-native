# My Grok Native

[![GitHub Actions](https://github.com/forever-zephyr/my-grok-native/actions/workflows/build.yml/badge.svg)](https://github.com/forever-zephyr/my-grok-native/actions/workflows/build.yml)

My Grok 的独立轻量版，使用 C++17 共享聊天、账号、网络和存储逻辑。Android 使用 Kotlin、Jetpack Compose 与 Material 3 Expressive。Windows 使用原生 Win32 Unicode 控件。无需本地后台服务、WebView 或 Electron。

这是独立开发的第三方客户端，沿用 My Grok / [RikkaHub 3.4.1](https://github.com/rikkahub/rikkahub/tree/3.4.1) 的 [AGPL-3.0](LICENSE) 开源许可。与 Grok 官方无隶属关系。

## 下载与第一次使用

1. 打开 [Actions](https://github.com/forever-zephyr/my-grok-native/actions/workflows/build.yml)，登录 GitHub 后选择主分支最近一次全部通过的运行，在 Artifacts 中下载对应压缩包。
2. Windows 10/11 x64 解压后运行 `MyGrok.exe`。Android 8.0 及以上的 ARM64 手机安装压缩包内的 APK。应用 ID 为 `dev.mygrok.nativeapp`，可与旧版共存。
3. 点击「添加账号」，输入名称和个人 [Grok API Key](https://console.x.ai/team/default/api-keys)。先用默认模型 `grok-4.7`，或填写账号可用的模型 ID。保存后可在编辑页按已保存的配置获取模型列表。
4. 切换账号时，列表只显示当前账号的对话。新建对话使用该账号的默认模型，旧对话继续使用原模型。Windows 支持 `Ctrl+Enter` 发送、`Ctrl+N` 新建对话。
5. 「退出账号」清除本机保存的密钥和代理认证，保留历史。「删除账号」同时删除该账号的本地对话。需要在服务端撤销密钥时，请到官方控制台操作。

**API 独立计费**。当前版本使用[官方 API](https://docs.grok.com/developers/quickstart)，尚未接入个人订阅 OAuth、GitHub 登录或网页会话。当前侧重文本对话，未迁移旧版的附件、语音、工具调用和其他模型提供商。

Actions 提供测试构建。Windows 程序未做代码签名。Android 使用运行器生成的临时测试签名，不同构建可能无法直接覆盖安装，升级前请先导出备份。请勿将测试构建当作正式签名版本分发。

## 代理与存储

- 每个账号可分别选择直连（留空）、HTTP CONNECT（如 `http://127.0.0.1:8080`）或代理解析域名的 SOCKS5（如 `socks5h://127.0.0.1:1080`）。支持域名和 IPv4。直连会跳过环境代理，设备 VPN 仍可能影响流量。代理失败时不会改用直连。
- 认证在独立的密码框中填写 `用户名:密码`。留空沿用同一代理的认证。变更代理地址会清除旧认证。HTTP Basic 和 SOCKS5 认证在到达代理前可能以明文传输，请仅使用可信代理。
- 请求仅发送到 `https://api.grok.com/v1/models` 和 `https://api.grok.com/v1/responses`。验证 TLS 证书和主机名，禁止自动重定向。聊天请求设置 `store=false`，服务商的数据处理仍以其官方政策为准。
- API Key 与代理认证分别按账号保护。Android 使用 Android Keystore 的 AES-GCM，Windows 使用当前用户的 DPAPI。账号名称、代理地址与历史存储于本地 SQLite，**聊天内容未加密**。Android 放在应用私有的 noBackupFilesDir，Windows 放在 `%LOCALAPPDATA%\MyGrokNative\chat.db`。
- 只将完整成功的一问一答写入历史。停止、断线或响应不完整时保留输入，停止本地请求无法撤销已发生的 API 用量。
- 历史列表每页 50 条，聊天页至多显示最近 50 轮、2 MiB。发送时最多带最近 20 轮、256 KiB 的完整上下文。单次输入上限 64 KiB，回答上限 1 MiB。这些限制按 UTF-8 字节数计算。

## 在 Android 与 Windows 间迁移

在 Android 顶部「账号与备份」或 Windows 左下角选择「导出全部」，在另一端选择「导入备份」。两个平台共用 `my-grok-native` 版本 1 的 JSON 格式。仅接受本项目导出的文件，旧版 RikkaHub 备份不兼容。

**备份是明文文件**，包含全部账号名称、模型、代理地址及对话，排除 API Key 和代理认证。请使用安全的文件传输方式。导入会创建新账号，重名自动追加编号，不覆盖已有对话。核对代理地址后再补填密钥。单个文件最多 16 MiB、256 个账号。解析或保存失败会回滚本次导入。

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

Linux 使用 AddressSanitizer 与 UndefinedBehaviorSanitizer 检查共享代码。Windows 运行同一套核心用例，并验证 Win32 窗口、Unicode 和 DPAPI。Android 分别构建 ARM64 与 x86_64，使用托管模拟器验证 Compose 录入、JNI、Keystore 与导出。测试不会登录真实账号或产生推理费用，无法替代真实 API、代理和物理设备验收。

### 依赖来源

| 组件 | 许可 | 用途 |
| --- | --- | --- |
| [SQLite 3.55.0](https://sqlite.org/src/) | Public domain | 本地数据库 |
| [nlohmann/json 3.12.0](https://github.com/nlohmann/json/tree/v3.12.0) | MIT | JSON 解析与序列化 |
| [curl 8.24.0](https://github.com/curl/curl/tree/curl-8_24_0) | curl | 共享 HTTP、代理及流式传输 |
| [Mbed TLS 3.6.8](https://github.com/Mbed-TLS/mbedtls/tree/mbedtls-3.6.8) | Apache-2.0 或 GPL-2.0-or-later | Android TLS，使用系统根证书 |
| [AndroidX](https://android.googlesource.com/platform/frameworks/support/)、[Kotlin](https://github.com/JetBrains/kotlin)、[kotlinx.coroutines](https://github.com/Kotlin/kotlinx.coroutines) | Apache-2.0 | Android 界面与生命周期 |

各 Android 依赖版本见 [Gradle 配置](android/app/build.gradle.kts)。Windows 使用系统提供的 Schannel、DPAPI、Win32 和通用对话框。这些属于平台接口，受 Windows 自身许可约束。项目不附带第三方闭源网络 SDK。
