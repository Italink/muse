# 使用进程内 MCP 作为 Agent 控制入口

2026-11-27，依据用户要求，让运行中的 muse 本体接受 Agent 指令；任务见 [#31](https://github.com/Italink/muse/issues/31)。选择进程内、仅 loopback 的 MCP Streamable HTTP Server，而不是另一套 CLI 或启动一个独立业务进程。

stdio 通常由客户端创建并管理子进程，不适合多个 Agent 连接用户已经启动的桌面宿主。Streamable HTTP 可以连接现有实例，并避免第二份壁纸、音频与参数状态。首版采用 stateless JSON response，不维持 MCP Session、不提供 SSE 订阅；客户端通过带 generation 的状态查询确认异步页面已就绪。

`McpServer` 封装 Transport、JSON-RPC、工具 schema 与 resources，`PackageWriter` 封装受限目录下的完整包校验、安装和备份；两者不依赖 WebEngine。`App` 注册业务操作，壁纸选择和参数更新与 Hub 共用逻辑，截图与错误来自真实 `WebSurface`。内容 Bridge 保持原有限权，不能借页面调用 MCP 业务。

Server 仅监听 `127.0.0.1`，所有请求使用本机随机 Bearer token，拒绝浏览器 Origin 与不匹配的 Host，并限制连接数、请求大小与等待时间。发现文件和 token 文件仅 owner 可读写；Windows 使用受保护的 owner-only DACL。默认端口占用时回退至动态端口，由当前数据目录的 `mcp.json` 提供实际地址。

包写入仅接受包内相对路径与完整文件集，先暂存并复用 Host 的包扫描校验，再切换用户目录中的包。显式替换保留旧目录，切换失败恢复旧目录；拒绝覆盖内置包。不提供任意 Shell、任意文件路径写入或通用页面 JavaScript 执行。代价是首版上传有大小限制，且只有持有本机凭证的本地 Agent 可连接；远程代理和网页客户端不在本次范围内。

离线渲染任务对本机输入音频与输出视频路径边界的补充修订见 [ADR 0010](0010-offline-render-mcp-extension.md)。
