# nlohmann/json

`apps/muse` 使用 [nlohmann/json](https://github.com/nlohmann/json) 单头文件解析 Wallpaper / Widget Manifest、设置状态与 MCP 协议载荷。

- 上游版本：`v3.12.0`
- 许可证：MIT（见同目录 [`LICENSE.MIT`](LICENSE.MIT)）
- 单头文件来源：`https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp`
- SHA256：`AAF127C04CB31C406E5B04A63F1AE89369FCCDE6D8FA7CDDA1ED4F32DFC5DE63`

`tools/build-muse.ps1` 在构建时自动下载并校验上述 SHA256，不把庞大的单头文件直接提交至 Git；打包对应源码包 `muse-source.zip` 时再将校验后的 `json.hpp` 复制回本目录。离线构建可通过 `-DMUSE_JSON_INCLUDE_DIR=<包含 json.hpp 的目录>` 指定本地副本。
