# 安全策略

## 支持范围

当前维护 `main` 分支及最新发布的 Windows x64 构建版本。

## 报告安全漏洞

如果您发现安全漏洞（例如本地 MCP Server 鉴权绕过、WebEngine 沙箱逃逸、目录穿越、任意文件读写等），请**不要**直接在公开 Issue 中披露利用细节。

请通过以下方式私下联系维护者：

- 使用 GitHub 仓库的 **Security Advisories（Report a vulnerability）** 通道提交报告。

报告时请尽量提供：
- 受影响的模块与 commit / 版本号；
- 最小复现步骤或 PoC；
- 潜在影响评估及可能的修复建议。

## 设计安全边界说明

- **进程内 MCP Server**：仅监听本地回环地址 `127.0.0.1`，要求携带随机生成的 Bearer token，令牌文件 `mcp.json` 写入当前用户 `%LOCALAPPDATA%/muse/` 且设置为仅当前用户可读（owner-only ACL）。切勿将 `mcp.json` 或 Bearer token 提交至代码仓库或共享给不受信任的第三方。
- **WebSurface 隔离**：每个壁纸、挂件与 Hub 视图使用独立的 off-the-record Profile 与自定义 `muse://` origin，通过 CSP 与请求拦截禁止外部网络资源、本地文件访问、子 frame 导航、弹窗与文件下载。
- **外部歌词查询**：`NowPlaying` 模块仅按当前媒体曲目向公开歌词服务发起只读 HTTPS 请求，不上传本地音频流或用户凭据。
