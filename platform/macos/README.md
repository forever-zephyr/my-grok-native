# macOS 预留接口

后续原生窗口通过 Objective-C++ 调用 core/engine.hpp 的 native::run。让单个后台队列持有数据库路径和取消标志，流式 Sink 回到主线程。Vault 通过 Keychain 按账号和用途隔离，浏览器回调用 NSWorkspace 打开系统浏览器。数据库放入 Application Support，文件访问由系统面板授权。
复用核心的 SQLite、备份、WebDAV 和 Transport，单独适配系统根证书。启用 Apple 构建时再新增窗口目标及 macOS Actions 测试。目前仅预留接口，未发布 macOS 客户端。
