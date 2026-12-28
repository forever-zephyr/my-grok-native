# My Grok Native 开发规范

- 本地只读写源码、文档和 Git 元数据，禁止本地构建、执行测试或运行制品。使用 $gitas 经 pm 推送到现有同名 GitHub 项目，逐次核对 GitHub Actions 的提交、作业、日志和最终制品。额度不足且允许开源时才启用对应的 _pub 构建仓库，私有发布凭据只能放在私有发布端。
- 共享业务、配置、网络与存储使用 core/ 下自研 C/C++ 或成熟、活跃、源码公开的库。审查来源、许可证、维护情况、版本和哈希，更新 tools/sources.py、Android 运行依赖锁与 SBOM。禁止提交凭据、闭源 SDK 或预编译依赖。
- Win32 Unicode、Compose/JNI、Linux CLI 复用同一引擎，macOS 预留见 platform/macos/。保持界面简洁，版本来自 VERSION，显示于标题或顶栏。
- 发行 Windows 独立 EXE，验证系统 DLL 白名单。Linux 使用 musl，验证无 PT_INTERP/DT_NEEDED。超过 20 MiB 的 EXE/ELF 用校验过的 UPX 压缩，复测后再生成清单、摘要和签名。
- CLI 必须验证 --version、--verison、-v 打印非空当前版本并成功退出。-h 列出全部参数、含义、默认值和最新的默认及完整示例。普通阶段日志和 -d、-debug、--debug 的每行诊断均以可读年月日时分秒开头，诊断需更详细且不含密钥。仅 -color 可开启颜色，Linux 支持彩色终端，Windows 需检测支持，不支持、重定向或 NO_COLOR 时纯文本。
- 在 tests/ 放置可执行用例，在 Actions 做真实数据库、文件、回环网络、设备和平台集成测试，不能只依赖模拟。覆盖正常路径、错误回滚、同步冲突和密钥隔离。
- README.md 同步记录设计、模块、数据流、依赖、扩展接口、配置、参数和示例。外部文档、协议、兼容性或排错信息不足或过时时使用 $tavily，并结合官方文档和远端运行证据核实。
