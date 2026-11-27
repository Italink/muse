# muse Agent 控制

muse 内置 MCP Server，运行中的 `muse.exe` 就是 Agent 的执行入口，不需要另一个 CLI 或 C++ 开发环境。Agent 负责生成 Wallpaper Package / Widget Package，muse 负责校验、运行与返回真实结果。实现任务：[#31](https://github.com/Italink/muse/issues/31)；取舍见 [ADR 0007](adr/0007-in-process-agent-mcp.md)。

## 使用入口

1. 启动完整发行目录中的 `muse.exe`，保留 Qt、WebEngine 和资源目录。
2. 给 Agent 使用发行包的 [.agents/skills/muse-control/SKILL.md](../.agents/skills/muse-control/SKILL.md)。客户端连接和 HTTP 示例见 [connection.md](../.agents/skills/muse-control/references/connection.md)。
3. Agent 从当前数据目录的 `mcp.json` 读取地址与认证信息。默认数据目录是 `%LOCALAPPDATA%/muse/`，不是 EXE 所在目录。

Server 使用 Streamable HTTP，默认 URL 为 `http://127.0.0.1:38684/mcp`；端口被占用时回退至可用端口，应以发现文件为准。Token 随数据目录保持稳定。退出宿主后发现文件删除；关闭 Hub 仅隐藏窗口，MCP 仍可调用。

MCP 是本机控制能力，不是外网 Web API。所有请求要求 Bearer token，拒绝浏览器 Origin、错误 Host、未授权请求和过大请求；凭证文件仅 owner 可读写。不要将 token 放入壁纸、截图、报告或共享配置。不同 Agent 共用同一宿主状态，修改操作顺序执行。

## 能力

以 `tools/list` 返回的 `inputSchema` 为参数来源：

| Tool | 行为 |
| --- | --- |
| `muse_get_state` | 当前壁纸、挂件、真实音频快照、页面就绪状态、generation 和 JavaScript 错误 |
| `muse_list_packages` | 已安装包与参数声明 |
| `muse_get_package` | Manifest、当前参数和包内文件清单 |
| `muse_read_package_file` | 读取已安装包内文件，返回 SHA256；不读取任意文件系统路径 |
| `muse_install_package` | 暂存、校验或安装完整包；显式替换时备份原目录并刷新内容库 |
| `muse_apply_wallpaper` | 与 Hub 同一壁纸选择操作 |
| `muse_reload_packages` | 重新扫描目录、重建活动页面，保留有效参数和活动包 ID |
| `muse_set_settings` | 按 Manifest 原子校验参数 patch，持久化并同步页面、Hub 和 Analysis Engine |
| `muse_set_widget` | 启用或关闭挂件，仍受四个活动挂件限制 |
| `muse_capture` | 返回真实渲染窗口的 PNG image content 与所属 ID、generation，不是生成效果图 |

`resources/list` 提供包规范和最小壁纸模板：`muse://docs/wallpaper`、`muse://docs/widget`、`muse://templates/wallpaper`。规范随发行目录部署，创作无需源码。

应用、安装刷新和重载不等待 WebEngine 加载完成。Agent 需确认目标 ID、`ready=true`、`page.loaded=true` 以及最新 generation，再截图检查。`audioFrame` 表示输入数据；它不能单独证明页面实际绘制了频谱。`preview=true` 或 `mounted=false` 也不能作为桌面挂载成功的证据。

安装使用完整替换而非增量 patch：最多 256 个文件、解码后 6 MiB，HTTP 请求最多 8 MiB。仅允许包内 portable 路径，拒绝 links / junctions。内置包不能被此接口覆盖；复制创作时分配新 ID。替换结果中的 `backup` 是原包完整目录，可通过同一工具重新安装恢复。首版不提供任意 Shell、通用页面 JS evaluate、SSE 订阅、远程访问或超大素材上传。

## 验证

协议与包事务测试不需要 WebEngine：

```powershell
ctest --test-dir build/muse-qt-mcp -R '^muse.app.mcp$' --output-on-failure
```

真实宿主的端到端测试使用官方 Python MCP SDK（本次验证版本 `1.30.0`），运行前在独立 Python 环境安装 `mcp>=1.25,<2`：

```powershell
python apps/muse/tests/McpIntegration.py `
  build/muse-qt-mcp/apps/muse/Release/muse.exe `
  tests/fixtures/tone.ogg build/agent-mcp/integration
```

测试启动独立数据目录的预览实例，不干预默认实例；真实调用全部十个工具，覆盖校验、安装、应用、参数与 Engine 同步、原子失败、重载、错误读取、截图、备份与额外副本恢复、挂件启停及原状态恢复。报告记录 EXE SHA256、工具输入与结果，截图字节单独保存，不记录 token。文件音频与窗口预览不等于实际系统采集或桌面挂载验收。
