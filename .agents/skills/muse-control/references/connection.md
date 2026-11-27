# 本机 MCP 连接

muse 与 MCP Server 是同一个进程。Transport 是 stateless Streamable HTTP，使用 JSON response，不提供 SSE 订阅或独立 CLI。默认端口为 `38684`；被占用时自动选取可用端口，因此以发现文件的 `url` 为准。

## 原生 MCP Client

读取 `%LOCALAPPDATA%/muse/mcp.json`（自定义数据目录则读取其 `mcp.json`）：

- Server URL：`url`。
- HTTP header：`Authorization: Bearer <token>`。
- Transport：Streamable HTTP。

把这些值填入当前 Agent 客户端支持的 MCP 连接配置。配置格式因客户端而异；不要把普通 REST connector 当成 MCP。Token 在同一数据目录下保持稳定，muse 退出时删除发现文件；重启后重新读取，不能仅凭旧发现文件推断宿主存活。

## 没有原生 MCP 连接时

可通过本机 HTTP 工具调用同一 Server；这不是另一套业务入口。下面是 PowerShell 的最小握手及工具查询：

```powershell
$connection = Get-Content -LiteralPath "$env:LOCALAPPDATA/muse/mcp.json" -Raw | ConvertFrom-Json
$headers = @{
    Authorization = "Bearer $($connection.token)"
    Accept = 'application/json, text/event-stream'
    'MCP-Protocol-Version' = '2025-11-25'
}
function Invoke-MuseMcp($method, $parameters, $requestId = 1) {
    $body = @{jsonrpc='2.0'; id=$requestId; method=$method; params=$parameters} | ConvertTo-Json -Depth 100 -Compress
    Invoke-RestMethod -Uri $connection.url -Method Post -Headers $headers -ContentType 'application/json; charset=utf-8' -Body ([Text.Encoding]::UTF8.GetBytes($body))
}
$null = Invoke-MuseMcp 'initialize' @{protocolVersion='2025-11-25'; capabilities=@{}; clientInfo=@{name='muse-agent'; version='1'}}
$notification = @{jsonrpc='2.0'; method='notifications/initialized'} | ConvertTo-Json -Compress
$null = Invoke-RestMethod -Uri $connection.url -Method Post -Headers $headers -ContentType 'application/json' -Body $notification
Invoke-MuseMcp 'tools/list' @{}
Invoke-MuseMcp 'tools/call' @{name='muse_get_state'; arguments=@{}}
```

后续使用 `tools/list` 返回的 `inputSchema` 构造参数，不另行维护接口缓存。`tools/call` 的业务错误在 `result.isError`，协议错误在顶层 `error`；两者均不能忽略。截图位于 `result.content` 中 `type=image` 的 Base64 PNG，文本/结构化结果不含图片字节。

## 诊断

- 发现文件不存在：宿主未启动、已退出、正在运行旧版本，或 MCP 启动失败。检查实际 EXE 与数据目录；不要为了连通而关闭安全检查。
- HTTP 401：重新读取 token；不要把它放进 URL、壁纸资源或日志。
- HTTP 403：仅支持 `127.0.0.1`，Host 必须匹配实际端口，带 `Origin` 的浏览器请求被拒绝。不允许公网代理或 `0.0.0.0` 监听。
- HTTP 405：GET/SSE 和 DELETE session 均不支持；使用 POST。
- HTTP 406：Accept 必须包含 `application/json` 和 `text/event-stream`。
- 安装失败：包最多 256 个文件、解码后 6 MiB，单请求最多 8 MiB；路径禁止绝对路径、反斜线、`..`、links 和 junctions。大素材尚不支持通过此接口上传，不要拆包分批覆盖。
- `ready=false`：检查包是否发送 Bridge v1 `ready`，查看 `page.errors`；`audioFrame=null` 或空频带不是运行成功的依据。

同机同账户内的不同 Agent 共用 muse 状态，应避免并发修改同一包或用户当前壁纸。只读查询可并行，修改与验证顺序执行。
