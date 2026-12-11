# muse UI / UX 与应用图标审查报告

核查日期：2026-12-11。审查基线为当前工作树 `0cb7d4d`（Windows 11 上的 **muse Qt 6.12.1 宿主**），覆盖 **Hub**（Web 界面与 **Wallpaper Package** / **Widget Package** 参数页）、Native Qt 窗口外壳（`HubChrome`）、系统托盘菜单（`TrayMenu` / `PopupStyle`）、**Desktop Widget** 悬浮工具栏与 **Widget Editing Mode**（`WidgetToolbar` / `WidgetEditFrame`）以及应用图标（`Muse.ico`）。

全部结论基于一手源码、内置内容包 Manifest、实机自动验收截图（`build/muse-residency/apps/muse/{chrome-check,menu-check-1.5,widget-host-check}/`）、WCAG 2.1 相对亮度实算以及 `Muse.ico` 逐帧像素解码，不以臆测替代代码证据。

---

## 执行摘要：最值得优先改的 6 件事

1. **修复默认主题对比度与深色主按钮不可读（P0）**：默认浅色主题下次级文案、状态横幅、按钮、开关轨道大面积低于 WCAG AA 标准（`1.13:1 – 2.98:1`）；深色主题下主 CTA 按钮（应用壁纸 / 启用挂件）因白字叠亮青底，对比度低至 **`2.11:1`**。
2. **修复默认窗口 2px 断点失效与参数页排版（P0）**：Hub 默认宽 `1100px`，扣除 `1px` 边框后视口仅 `1098px`，恰巧卡在 `@media (min-width: 1100px)` 之下导致双列设置失效；开关未右对齐、嵌套滑块左缘逐级阶梯错位、超宽滑块达 `700px+` 且深色模式右侧常驻灰白色 Chromium 经典滚动条。
3. **补齐 Native-to-Web 视觉接缝与窗口细节（P0）**：`HubChrome` 右侧 5 个按钮以 `y=5, h=31` 截断标题栏底线并制造最大化右上角 5px 死区；默认浅色模式启动必闪黑屏（`WebSurface` 硬编码 `#181b24`）；`setMask` 导致 Win11 四角 1px 描边断裂、锯齿圆角与无窗口投影；深色顶栏 `#14171f` 与内容区 `#111b26` 存在色温断层。
4. **解决核心状态失真与高危误操作（P0）**：Hub 状态点永远发绿且不显示壁纸暂停态（手动/全屏暂停后 Hub 仍显示绿点运行中）；首次点 `×` 隐藏到托盘无任何提示；**Widget Editing Mode** 缺少「完成编辑」按钮或点击外部/`Esc` 退出方式，工具栏仅有的 `×` 直接删除挂件，极易误点。
5. **收敛冗余导航并补全 `muse 设置` 与长参数表单（P1）**：首页 3 个不同文案入口指向同一个仅含 3 项控件的设置页，缺少主题、MCP 开关/状态、音频重连、Stems 模型诊断与包刷新入口；31–61 项参数页缺少搜索、单项重置、恢复默认确认/撤销，且滚动位置与折叠状态未按包隔离保留。
6. **彻底重制 `Muse.ico` 并打通品牌识别（P0）**：当前 [Muse.ico](../../apps/muse/Muse.ico) 是 2026-11-24 旧版 Win32 薰衣草紫主题的遗留物（`256×256` 帧仅 2 种 Alpha 值 `0/255`、零抗锯齿严重锯齿边缘、仅 `#B8C6FF` / `#222D59` 两色平涂），与现行青蓝品牌语言彻底割裂，且缺失 Windows 125%/150% DPI 所需的 `20px` / `40px` 帧。

---

## 一、P0 — 严重视觉缺陷、交互 Bug 与规范违背

### P0-1. 明暗两套主题大面积违反 WCAG 2.1 AA 对比度

新用户默认启用浅色主题（[App.cpp](../../apps/muse/App.cpp#L630)），但 [hub.css](../../apps/muse/hub/hub.css#L183-L205) 中的浅色 Token 过淡，且文件后半段覆盖规则（[hub.css](../../apps/muse/hub/hub.css#L236), [L303](../../apps/muse/hub/hub.css#L303)）将深色模式下原本 `7.00:1` 的深字主按钮（[hub.css](../../apps/muse/hub/hub.css#L39)）误覆写为纯白字：

| 主题与元素 | 前景 / 背景 | 实算对比度 | 判定（AA 文本 ≥ 4.5 / UI ≥ 3.0） | 源码位置 |
| --- | --- | ---: | --- | --- |
| 深色 `.action` 主按钮（应用壁纸 / 启用挂件） | `#ffffff` / `#32c3d8` | **2.11:1** | 严重不达标 | [hub.css](../../apps/muse/hub/hub.css#L9), [L303](../../apps/muse/hub/hub.css#L303) |
| 深色 `.action:hover` | `#ffffff` / `#22a9bf` | **2.80:1** | 不达标 | [hub.css](../../apps/muse/hub/hub.css#L10), [L304](../../apps/muse/hub/hub.css#L304) |
| 浅色 `.settings-status` / 徽标 / `.sidebar-action` | `#00abc7` / `#e7f8fc` | **2.51:1** | 严重不达标 | [hub.css](../../apps/muse/hub/hub.css#L190-L192), [L255](../../apps/muse/hub/hub.css#L255), [L310](../../apps/muse/hub/hub.css#L310) |
| 浅色 `.action` 主按钮 & `--accent` 文字链接 | `#ffffff` / `#00abc7` | **2.75:1** | 不达标 | [hub.css](../../apps/muse/hub/hub.css#L190), [L270](../../apps/muse/hub/hub.css#L270), [L303](../../apps/muse/hub/hub.css#L303) |
| 浅色 `--muted`（副标题、返回/重置按钮、下拉文案） | `#8c96aa` / `#f8fafc` | **2.84:1** | 不达标 | [hub.css](../../apps/muse/hub/hub.css#L185-L189), [L311](../../apps/muse/hub/hub.css#L311) |
| 浅色 `.library-hint p`（叠加 `opacity: .7`） | `#8c96aa`×0.7 / `#ffffff` | **~2.04:1** | 严重不达标 | [hub.css](../../apps/muse/hub/hub.css#L302) |
| 浅色未选中开关轨道 & 输入框边线 | `#edf1f6` / `#dfe5ee` on `#ffffff` | **1.13:1 / 1.27:1** | 几乎隐形 | [hub.css](../../apps/muse/hub/hub.css#L199-L200) |
| 浅色托盘菜单选中态文字 | `#008ea8` / `#e7f8fb` | **~3.7:1** | 低于小字 AA | [TrayMenu.cpp](../../apps/muse/TrayMenu.cpp#L86) |

此外，[hub.css](../../apps/muse/hub/hub.css#L88) 与 [L311](../../apps/muse/hub/hub.css#L311) 让「恢复默认」按钮在 `:enabled` 与 `:disabled` 下均使用 `--muted`，肉眼难以分辨当前是否可重置。

**建议**：拆分为 `--accent-fill`（用于按钮/滑块填充）与 `--accent-text`（用于文字，浅色下调暗至 `#00748a` 使白底对比度达 `5.37:1`、浅青底达 `4.92:1`）；深色 `.action` 改回深色文字（如 `#082029` on `#32c3d8` = `9.6:1`）；浅色 `--muted` 加深至 `#556275`（`5.86:1`），增强开关未选中态与输入框边框对比；`.back` 与 `.reset-settings:enabled` 使用 `--text`。

---

### P0-2. 默认窗口下双列设置失效（2px 偏差）+ 参数行排版与滚动条瑕疵

- **2px 断点 off-by-one**：默认 Hub 窗口宽 `1100px`（[App.cpp](../../apps/muse/App.cpp#L109)），但非最大化态 `HubChrome` 添加了四周 `1px` 边距（[HubChrome.cpp](../../apps/muse/HubChrome.cpp#L317-L318)），使 Web 视口宽 **`1098px`**，恰好无法命中 `@media (min-width: 1100px)`（[hub.css](../../apps/muse/hub/hub.css#L94-L96)）。实机截图 `wallpaper-settings-light.png` / `widget-settings-light.png` 证实默认尺寸退化为单列，滑块被拉长至 ~700px，扫视「左标签 → 右数值」跨度过大。
- **双列列重失衡**：`renderSettingColumns()` 在 `updateVisibility()` 前按 DOM 总字段数分列（[hub.js](../../apps/muse/hub/hub.js#L216-L231)），计入了默认隐藏的 `高级` 与 `环形` 分支。实测启用双列后，`rain-glass` 默认可见项为左 **17** vs 右 **5**（3.4× 失衡），`now-playing` 为左 **7** vs 右 **22**（3.1× 失衡）。
- **开关位置与嵌套滑块左缘错位**：`.field` 固定两列 `clamp(105px, 28%, 184px) minmax(0, 1fr)`（[hub.css](../../apps/muse/hub/hub.css#L129)），`.control` 左对齐（[hub.css](../../apps/muse/hub/hub.css#L143)）。实机截图 `settings-light.png` / `settings-light-narrow.png` / `widget-settings-light.png` 显示：
  - 宽屏下开关孤零零悬浮在距左 ~220px 处，右侧空出 700px+ 死白；窄屏下「全屏时自动暂停壁纸」因标签列被压窄而折行成孤字「纸」，而开关右侧仍空着 140px+。
  - `.setting-children` 逐层增加左缩进（`22px`、`+14px`，[hub.css](../../apps/muse/hub/hub.css#L137-L139)），但标签列宽未等量补偿，导致不同深度的滑块左起点阶梯状右偏（见 `widget-settings-light.png`）。
- **默认 Chromium 经典灰色滚动条**：[hub.css](../../apps/muse/hub/hub.css#L29) 仅写了 `scrollbar-gutter: stable;`，未定制 `::-webkit-scrollbar`，导致深色模式（`home-dark.png`、`home-dark-maximized.png`）右侧常驻一条带上下箭头的亮灰色粗滚动条，视觉突兀且即使内容不满一屏也占位。

**建议**：将双列断点降至 `960px`；`renderSettingColumns()` 按默认可见项计重分配（切分支时不跨列重排）；布尔开关行右对齐（或 `justify-content: space-between`），并约束单列/双列最大内容宽度；调整 `.setting-children` 标签列宽补偿使同列控件左缘对齐；为明暗两套主题定制细窄圆角 `::-webkit-scrollbar`（移除无意义的常驻轨道）。

---

### P0-3. `HubChrome` 底线截断、启动黑屏闪白与 Win11 窗口框缺陷

1. **标题栏底线右侧断裂 + 最大化关闭键 5px 死区**：`HubChrome` 高 `36px` 并在 `y=35` 绘 1px 底线（[HubChrome.cpp](../../apps/muse/HubChrome.cpp#L188), [L269-L270](../../apps/muse/HubChrome.cpp#L269-L270)），但右侧 5 个 `CaptionButton` 尺寸 `44×31` 摆放在 `y=5..35` 并以不透明色填满整个矩形（[HubChrome.cpp](../../apps/muse/HubChrome.cpp#L22), [L41](../../apps/muse/HubChrome.cpp#L41), [L275](../../apps/muse/HubChrome.cpp#L275)），直接抹掉了右侧 `220px` 底线（`home-light.png` / `settings-dark.png` 清晰可见），且窗口最大化时屏幕最右上角 `(w-1, 0)` 5px 无法点中关闭键（违反 Fitts's Law）。同时顶部/右侧 `5px` `ResizeHandle` 压在按钮和滚动条外缘上（[HubChrome.cpp](../../apps/muse/HubChrome.cpp#L327-L336)）。
2. **默认浅色主题启动黑闪 & Resize 露黑边**：`WebSurface` 构造时硬编码深色背景 `#181b24`（[WebSurface.cpp](../../apps/muse/WebSurface.cpp#L200)），`hub.css` 默认 `:root` 为深色且等 WebChannel `ready` 往返后才切浅色（[hub.js](../../apps/muse/hub/hub.js#L502-L515)、[App.cpp](../../apps/muse/App.cpp#L900)），且 `applyTheme()` 从未同步更新 `page()->setBackgroundColor()`（[App.cpp](../../apps/muse/App.cpp#L357-L371)）。浅色用户每次启动都会先黑屏闪白，拖拽缩放时边缘露出深灰底缝。
3. **深色主题色温断层**：深色模式下 `HubChrome` 使用中性紫灰 `#14171f` / 外框 `#303646`（[HubChrome.cpp](../../apps/muse/HubChrome.cpp#L38), [L261](../../apps/muse/HubChrome.cpp#L261), [L320](../../apps/muse/HubChrome.cpp#L320)），下方 Web Hub（`#111b26` / `#182532`，[hub.css](../../apps/muse/hub/hub.css#L4-L5)）与 `PopupStyle`（`#182532` / `#304457`，[PopupStyle.cpp](../../apps/muse/PopupStyle.cpp#L104-L105)）则均为冷调深青蓝。
4. **Win11 圆角锯齿、四角断边与无投影**：`HubChrome` 对无边框窗口使用 `QWidget::setMask(QRegion(...))` 裁切 8px 圆角（[HubChrome.cpp](../../apps/muse/HubChrome.cpp#L319-L326)），底层 1-bit 区域裁切无抗锯齿、直接切掉 CSS 1px 直角边框的四个拐角，并关闭了 Windows 11 原生 DWM 圆角与投影，浅色 Hub 叠在浅色窗口上毫无层次边界。

**建议**：`CaptionButton` 调整为 `y=0, h=35` 让出 `y=35` 底线并贴紧最大化右上角；为 `WebSurface` 增加 `setSurfaceBackground(QColor)` 并在首帧加载前注入主题状态消除闪烁；抽取共享 C++ Theme Token 统一深色顶栏与内容区青蓝色温；在 `platform/windows/` 下（符合 [ADR 0006](../adr/0006-qt-desktop-host.md) 边界）接入 `DwmSetWindowAttribute(DWMWCP_ROUND)` + 原生阴影或使用抗锯齿自绘边框替代 `setMask`。

---

### P0-4. 参数树违规与 5 个前端/渲染真实 Bug

1. **跨列远距依赖违规**：[rain-glass/wallpaper.json](../../wallpapers/rain-glass/wallpaper.json#L319-L344) 的 `spectrumMirror` 与 `releaseMs` 将 `parent` 指向右列 `advanced`，同时 `visibleWhen` 依赖左列的 `showSpectrum: true`，切换左列开关会悄然改变右列布局，违反[参数布局原则](../agents/parameter-layout.md#L7-L9)；而 [SettingsTreeTests.js](../../apps/muse/tests/SettingsTreeTests.js#L29) 仅校验了 2 个包，漏测 `rain-glass` 与 `aurora-night`。
2. **颜色大小写导致「恢复默认」永久误亮**：所有 Manifest 颜色默认值为大写（如 `"#62D9FF"`，[spectrum-bars/wallpaper.json](../../wallpapers/spectrum-bars/wallpaper.json#L244)），`<input type="color">` 产出小写（[hub.js](../../apps/muse/hub/hub.js#L393)），而 [hub.js](../../apps/muse/hub/hub.js#L335) 做区分大小写的严格比较。
3. **首子项隐藏时残留顶边线**：[hub.css](../../apps/muse/hub/hub.css#L136) 使用 `.setting-node + .setting-node > .field`，遗漏 `:not([hidden]) ~`，导致 `now-playing` 切到「环形/连续线/双向」时首可见子项顶部多出一条横线。
4. **折叠分组卡片底部变直角**：[hub.css](../../apps/muse/hub/hub.css#L309) 无条件设 `border-radius: 9px 9px 0 0`，覆盖了 [hub.css](../../apps/muse/hub/hub.css#L106) 收起态的四角圆角规则。
5. **收到异步状态即整棵重建 DOM 丢焦点**：桌面缩放挂件、点 `#widget-toggle` 或 MCP 写参会触发 `settings.replaceChildren()`（[hub.js](../../apps/muse/hub/hub.js#L100), [L243](../../apps/muse/hub/hub.js#L243), [L321](../../apps/muse/hub/hub.js#L321)），直接关闭打开中的下拉框并销毁键盘焦点。

---

### P0-5. 运行与错误状态失真（假绿点、暂停态不可见、窄屏隐藏错误）

- **状态点永远发绿**：`#engine-state i` 默认绿点（[hub.css](../../apps/muse/hub/hub.css#L231)），尚未连上音频显示「正在连接音频」时已是绿灯；`#status:not(:empty)::before` 写死绿色（[hub.css](../../apps/muse/hub/hub.css#L260)），即便出现「无法保存设置」或「无法启动壁纸 · 等待恢复」（[App.cpp](../../apps/muse/App.cpp#L404), [L669](../../apps/muse/App.cpp#L669)）依然亮绿点。
- **壁纸暂停状态对 Hub 完全隐身**：`App::applyPlayback()` 只更新 `TrayMenu`（[App.cpp](../../apps/muse/App.cpp#L869-L882)），从未通知 Hub。用户从托盘手动暂停或触发全屏暂停后，Hub 仍显示绿点「桌面壁纸」且无恢复按钮。
- **状态横幅无分级语义色**：全部 5 个 `.settings-status` 横幅同为浅青色（[hub.css](../../apps/muse/hub/hub.css#L310)），错误与加载提示视觉等价。
- **故障提示在关键场景被隐藏**：宽 ≤ 760px 直接 `display: none` 藏掉首页音频状态（[hub.css](../../apps/muse/hub/hub.css#L322)）；Widget 设置页隐藏了 `#audio-status`（[hub.js](../../apps/muse/hub/hub.js#L235)），但 Widget 音频实际跟随壁纸频谱源（[apps/muse/README.md](../../apps/muse/README.md#L31)）。

---

### P0-6. 挂件编辑态（Widget Editing Mode）发现性差且误删风险高

- **唯一隐蔽入口**：仅支持在挂件上左键双击进入（[WebSurface.cpp](../../apps/muse/WebSurface.cpp#L332-L341)），禁用了右键菜单（[L208](../../apps/muse/WebSurface.cpp#L208)），Hub 全程未提示双击可编辑；且挂件含四周 `renderPadding`（默认 `55px` 透明辉光外扩区，[App.cpp](../../apps/muse/App.cpp#L521)）均响应 `app-region: drag`（[widgets/now-playing/widget.css](../../widgets/now-playing/widget.css#L5)），双击第一下易触发拖拽手抖误拖。
- **缺少“退出编辑”按钮，`×` 极易误关挂件**：浮层工具栏仅含 `[置顶] [设置] [×]` 3 个图标（见 `widget-light-pinned.png`），工具栏与挂件均带 `Qt::WindowDoesNotAcceptFocus`（[WidgetToolbar.cpp](../../apps/muse/WidgetToolbar.cpp#L12)、[App.cpp](../../apps/muse/App.cpp#L548)），既不能点桌面空白退出也不能按 `Esc` 退出；想关掉编辑框的用户极易误点 Tooltip 仅写 `"关闭"`（[WidgetToolbar.cpp](../../apps/muse/WidgetToolbar.cpp#L25)）的 `×`，直接移除整个挂件且无确认/撤销。
- **编辑边框辨识度弱且角标高亮残留**：实机截图 `radial-editing.png` 显示外框极细（1px 低透明灰蓝），在浅色背景几乎隐身；[WidgetEditFrame.cpp](../../apps/muse/WidgetEditFrame.cpp#L79) 覆写了 `mouseMoveEvent` 但未覆写 `leaveEvent`，鼠标离开 9px 边框环后角标卡死在青色 hover 态。

**建议**：增加右键挂件唤出编辑态/工具栏；在工具栏新增「完成编辑 (`✓`)」或支持点击桌面外部/`Esc` 退出，并以分隔线隔离「关闭挂件」且完善 Tooltip 文案；补齐 `WidgetEditFrame::leaveEvent`、加粗角标对比度并在缩放时显示实时像素尺寸气泡。

---

## 二、P1 — 信息架构、核心交互流与无障碍优化

### P1-1. 首页导航与入口冗余、信息气味错乱

实机截图 `home-light.png` / `home-dark.png` / `home-dark-maximized.png` 直观暴露了 4 处结构冗余：

1. **三套壁纸/挂件入口重叠**：宽屏下标题栏 `壁纸库 / 桌面挂件`（[HubChrome.cpp](../../apps/muse/HubChrome.cpp#L138)）、右栏 `.library-tabs` `壁纸 / 挂件`（[index.html](../../apps/muse/hub/index.html#L59-L62)）、左栏 `#manage-widgets`「管理桌面挂件」（[index.html](../../apps/muse/hub/index.html#L48)，切到挂件库也不隐藏）三者重复出现。
2. **三个不同名称按钮指向同一个 3 项设置页**：标题栏齿轮「muse 设置」、页头 `#quick-settings`「音频设置」、左栏底部 `#audio-settings-link`「调整音频采集」全部仅调用 `openAppSettings()`（[hub.js](../../apps/muse/hub/hub.js#L403-L404)），用户点「音频设置」却首先看到「桌面 / 开机自启」。
3. **进入 `muse 设置` 时标题栏 Tab 状态错位**：`settings-light.png` / `settings-dark.png` 可见，标题栏仍用青色下划线高亮「桌面挂件」，而齿轮图标无激活态（[HubChrome.cpp](../../apps/muse/HubChrome.cpp#L252-L256)）。
4. **低信息密度装饰块占屏**：左栏静态不可点击卡片 `.audio-card`（「随音乐，一起律动」）与底部 `本地内容 · 即时生效`、右栏常驻 `.library-hint`（「让桌面，拥有自己的节奏」，即便库中有壁纸仍常驻占 130px+ 高度，在 `home-dark-maximized.png` 中漂浮于大块空白正中央）。

**建议**：宽屏隐藏右栏重复的 `.library-tabs`（仅 `< 690px` 标题栏收起导航时展示，或在 `480–689px` 改用紧凑左对齐顶栏导航）；移除 `#quick-settings` 或让音频入口直达滚动高亮「音频采集」分区；将左栏 `.audio-card` 升级为真实的音频状态卡片（采集模式 + 实时连接态 + 一键重连）；`.library-hint` 仅在内容库为空或搜索无结果时展示；位于 `#app-settings` 时取消标题栏库 Tab 激活并高亮设置齿轮。

---

### P1-2. `muse 设置` 严重残缺：已实现宿主能力缺少 UI 入口

当前 `#app-settings`（[index.html](../../apps/muse/hub/index.html#L92-L126)）仅有 3 个控件（全屏暂停、开机自启、采集模式），且卡片固定左对齐 `max-width: 680px`（[hub.css](../../apps/muse/hub/hub.css#L90)），在 `1100px` 窗口下右半屏与下半屏大面积空白（见 `settings-light.png`）。多个已存在的宿主能力处于不可见或无恢复路径状态：

| 缺口 | 宿主已有能力 / 源码证据 | 用户痛点与建议 |
| --- | --- | --- |
| **主题与跟随系统** | 仅散落在顶栏无字图标、托盘和未公开快捷键 `Alt+T`（[hub.js](../../apps/muse/hub/hub.js#L44-L49)） | 在设置页新增「外观：浅色 / 深色 / 跟随系统」分段控制 |
| **MCP Server 隐私与状态** | 启动即监听 `127.0.0.1:38684/mcp` 并写 `mcp.json`（[App.cpp](../../apps/muse/App.cpp#L133), [L340](../../apps/muse/App.cpp#L340)） | 展示运行状态/端口/打开数据目录，并允许用户显式启停 |
| **音频采集重连与设备信息** | 采集出错仅拼接原始英文错误（[hub.js](../../apps/muse/hub/hub.js#L490)），只能切换模式绕行重启（[App.cpp](../../apps/muse/App.cpp#L929-L938)） | 增加中文可读说明、一键「重新连接」按钮及（规划中的）设备选择/电平反馈 |
| **声部分离（Stems）诊断** | [AudioRuntime.cpp](../../apps/muse/AudioRuntime.cpp#L74-L112), [L166](../../apps/muse/AudioRuntime.cpp#L166) 已有模型文件校验与 DirectML provider 状态 | 在音频分区展示当前构建是否包含分轨模型、加载状态与硬件后端 |
| **开机自启被系统禁用** | [App.cpp](../../apps/muse/App.cpp#L864-L865) 仅提示已被 Windows 禁用 | 增加快捷按钮调用 `ms-settings:startupapps` 直达系统设置 |
| **内容目录与手动刷新** | 已有 `reloadPackages()`（[App.cpp](../../apps/muse/App.cpp#L209)），Hub 无入口 | 增加「打开本地内容目录」与「重新扫描壁纸和挂件」按钮 |
| **关闭到托盘说明与提示** | `Main.cpp:19` + `App.cpp:115` 静默隐藏，全仓无 `showMessage` | 首次点 `×` 弹一次系统托盘提示，关闭按钮 Tooltip 改为「关闭到托盘」 |

同时建议为每项设置补齐一行简短辅助说明文案，并将 `#app-settings` 内容区居中（`max-width: 820px`）消除左重右空。

---

### P1-3. 壁纸与挂件操作流不对称、长参数页治理缺失

- **卡片操作效率低**：`widgets-light.png` 中挂件卡片没有任何状态徽标或开关按钮，用户无法看出挂件是否已启用、点击会发生什么；壁纸应用后强行跳回首页（[hub.js](../../apps/muse/hub/hub.js#L469-L474)），且成为当前壁纸后原 `#details` 中的 `id`/`version` 信息无法再查看。建议为卡片增加悬浮快捷动作（壁纸：直接「应用 / 设置」；挂件：状态角标 + 直接启停开关），在 `#settings` 副标题展示版本与包 ID。
- **31–61 项超长参数页缺少驾驭工具**：`spectrum-bars` 含 **61 项**、`now-playing` **39 项**、`rain-glass` **36 项**、`aurora-night` **31 项**。缺少参数搜索、全部折叠/展开、组内已修改计数和**单项恢复默认**；全局「恢复默认」无确认也无撤销（[hub.js](../../apps/muse/hub/hub.js#L444-L448)）。
- **状态记忆丢失**：切页无条件 `window.scrollTo(0, 0)`（[hub.js](../../apps/muse/hub/hub.js#L106)），从参数页去应用设置再返回直接丢掉滚动位置；`collapsedGroups` 按 `'wallpaper:' + group` 共享而非按 `packageId` 隔离（[hub.js](../../apps/muse/hub/hub.js#L294)）。
- **底层 DSP 参数直曝普通用户**：[spectrum-bars/wallpaper.json](../../wallpapers/spectrum-bars/wallpaper.json) 将 `Engine 分析`（变窗响应、峰宽、幅度曲线、谷底阈值、原生谱体比例）直接排在第 2 组默认展开且零解释；而 `aurora-night` 与 `rain-glass` 已正确收纳至 `高级` 折叠分支。建议统一分层并为专业项引入可选 `description` 字段展示悬浮/副行说明。
- **分组吞并与无条件参数**：[widgets/now-playing/widget.json](../../widgets/now-playing/widget.json) 声明 7 个组却因父子归属吞并成 `频谱` 单组 **21 项（3 层嵌套）**，`bloomRadius`（[L524-L534](../../widgets/now-playing/widget.json#L524-L534)）在 `bloomStrength = 0` 时仍显示。建议扩展 `visibleWhen` 支持非零/比较条件，并适度拆平单组堆积。

---

### P1-4. 桌面常驻、托盘菜单与多屏边界体验

- **系统托盘菜单（`TrayMenu`）**：
  - 实机截图 `tray-light-selected.png` / `tray-dark-selected.png` 视觉本身很干净，但菜单项仅 5 个（[TrayMenu.cpp](../../apps/muse/TrayMenu.cpp#L15-L20)），缺少当前壁纸状态/快捷切换与挂件快捷开关；托盘图标 Tooltip 写死 `"muse"`（[App.cpp](../../apps/muse/App.cpp#L345)），未反映当前壁纸或暂停状态。
  - `TrayMenu` 绑定 Hub 的 `lightTheme` 而非 Windows 任务栏主题（[App.cpp](../../apps/muse/App.cpp#L359-L367)），深色任务栏默认弹出亮白菜单显突兀。
  - `PopupStyle::icon()` 硬编码 `{1.0, 1.5, 2.0, 2.25, 3.0}` 生成 40 张 `QPixmap`/图标（[PopupStyle.cpp](../../apps/muse/PopupStyle.cpp#L21-L93)），每次打开工具栏重建 120 张且缺失 Windows 笔记本常见的 **125% / 175%** 档位；改用自定义 `QIconEngine` 实时矢量绘制即可零开销适配任意 DPR。
- **窗口管理与多屏挂件 Bug**：
  - **最大化还原丢失**：先最大化再最小化，通过托盘或单实例唤回时被 `showNormal()` 强制还原为普通窗口（[App.cpp](../../apps/muse/App.cpp#L141)、[Main.cpp](../../apps/muse/Main.cpp#L74)）。
  - **副屏挂件工具栏飞回主屏**：挂件在副屏半离屏导致 `bounds.center()` 落出屏幕时，`screenAt(bounds.center())` 返回空并回退 `primaryScreen()`（[WidgetToolbar.cpp](../../apps/muse/WidgetToolbar.cpp#L91-L92)），使工具栏瞬间瞬移回主屏；工具栏右对齐 `bounds.right() - width()`（[L96](../../apps/muse/WidgetToolbar.cpp#L96)）未扣除 4px 阴影边距与 `right()` 1px 偏移。
  - **置顶切换三重闪烁**：点击置顶触发 `hide()` → 退出编辑态 → 改 flag → 重建 120 张 pixmap → `show()` → 重进编辑态（[App.cpp](../../apps/muse/App.cpp#L487-L489)、[WidgetToolbar.cpp](../../apps/muse/WidgetToolbar.cpp#L48-L60)）；非置顶态下工具栏取消置顶且无父窗口（[L47](../../apps/muse/WidgetToolbar.cpp#L47)），易被压到挂件下方。
  - **拖离屏恢复延迟**：依赖 5 秒周期 `recoverDesktop()`（[App.cpp](../../apps/muse/App.cpp#L446)），松手后 5 秒突然弹回显诡异，应在拖拽结束即校验。

---

### P1-5. 控件打磨与无障碍 / 键盘交互

- **颜色输入不能手输或粘贴 Hex**：[hub.js](../../apps/muse/hub/hub.js#L389) 用只读 `<output class="hex-value">`，既不可编辑又隐含 `role="status"` 造成拖拽取色时读屏刷屏。建议改为可编辑 `#RRGGBB` 文本框。
- **键盘导航与焦点体验**：
  - 缺少全局 `Escape` 返回上级页面（[hub.js](../../apps/muse/hub/hub.js#L44-L49)）。
  - 进设置页时焦点自动落在 `← 返回` 上并呈现粗双圈焦点框（见 `settings-light.png`、`widget-settings-narrow.png`）；返回时未还原焦点至原触发按钮（[hub.js](../../apps/muse/hub/hub.js#L405-L417)）。
  - `HubChrome` 居中 `NavigationButton` 未设 `Qt::StrongFocus` 也未绘焦点框（[HubChrome.cpp](../../apps/muse/HubChrome.cpp#L133-L181)）；搜索框 `:focus-within` 叠加原生 `outline` 出现双焦点框（[hub.css](../../apps/muse/hub/hub.css#L294-L295)）。
- **交互态与可点尺寸**：
  - 开关缺 `role="switch"`、无滑动过渡、无 `:hover` / `:disabled` 样式（[hub.css](../../apps/muse/hub/hub.css#L154-L169)）；滑块 hover 规则设为同色 `var(--accent)` 属于无效声明（[hub.css](../../apps/muse/hub/hub.css#L147)）；`CaptionButton` 与 `NavigationButton` 缺 pressed 态区分；`QToolTip` 未同步主题呈 Fusion 默认直角气泡（[App.cpp](../../apps/muse/App.cpp#L360-L365)）。
  - 触控/点击热区偏小（< 24px）：`.library-tabs button` 21px、开关 17px、滑块热区 14px（[hub.css](../../apps/muse/hub/hub.css#L144-L159), [L287](../../apps/muse/hub/hub.css#L287)）。
  - 卡片 `aria-label` 写成 `item.name + '设置'` 屏蔽了「使用中/已启用」状态（[hub.js](../../apps/muse/hub/hub.js#L144)）；`#package-count` 挂 `role="status"` 导致每次键入搜索打断读屏（[index.html](../../apps/muse/hub/index.html#L58)）；`prefers-reduced-motion` 未关闭卡片 hover `translateY(-2px)`（[hub.css](../../apps/muse/hub/hub.css#L251), [L342](../../apps/muse/hub/hub.css#L342)）。

---

## 三、P2 — 排版美感、响应式边界、SVG 一致性与术语统一

1. **极小字号与层级倒挂**：全站大量使用 `8px–11px` 字号（`.section-kicker` `8px`、`.local-note` / `#package-count` `9px`、状态/Tab/排序 `10px`，[hub.css](../../apps/muse/hub/hub.css#L248-L302)），在 Windows `Microsoft YaHei UI` 上发虚；设置分组标题 `<summary>` 被覆写为 `12px`（[L309](../../apps/muse/hub/hub.css#L309)），反比组内字段标签 `13px`（[L126](../../apps/muse/hub/hub.css#L126)）更小；混用 `550/650` 非标准字重与 9 种杂乱圆角，且 `hub.css` 存在三层叠加覆写与旧版靛蓝死规则（[L37-L43](../../apps/muse/hub/hub.css#L37-L43), [L206-L209](../../apps/muse/hub/hub.css#L206-L209)）。建议建立 `12 / 13 / 15 / 20px` 清晰字号阶梯与 4 档圆角 Token 并合并清理 CSS。
2. **宽屏与窄屏视觉失衡**：
   - 最大化宽屏（见 `home-dark-maximized.png`）左侧栏按 `30%` 膨胀至 **`528px`**（[hub.css](../../apps/muse/hub/hub.css#L243)），且 `align-items: stretch` + `.sidebar-footer { margin-top: auto }`（[L272](../../apps/muse/hub/hub.css#L272)）在左栏中部撕开 400px 空白沟壑。应锁定左栏 `clamp(240px, 24%, 320px)` + `align-items: start`。
   - 窄屏 `440px`（见 `home-light-narrow.png`）中 `#current-card` 沿用了 `@media (max-width: 760px)` 的 `max-width: 320px`（[hub.css](../../apps/muse/hub/hub.css#L320)），导致单列下卡片右侧留出 ~40px 错位缺口。
   - 窄屏设置页 `.exact-value` 仅 `49px`（[hub.css](../../apps/muse/hub/hub.css#L177)），会截断 `0.0225` 或 `-5000`；`.field-label` 使用 `overflow-wrap: anywhere`（[L142](../../apps/muse/hub/hub.css#L142)）会把英文词 `Engine` 劈成两截，应改为 `break-word`。
   - 多包扩展性：[Packages.h](../../apps/muse/Packages.h#L120-L125) 将所有缩略图以 Base64 塞入 `catalog` JSON，30 个包每次状态更新会重传 ~10MB JSON；长远应改为 `muse://` 本地资源 URL。
3. **Web SVG 图标几何与切换 Bug**：
   - 切到「桌面挂件」页时，页头大图标 `.page-symbol` 未从 `#icon-wall` 切为 `#icon-widget`（[index.html](../../apps/muse/hub/index.html#L27)、[hub.js](../../apps/muse/hub/hub.js#L112-L121)，见 `widgets-light.png`）。
   - `#icon-settings` 手写 17 顶点 SVG 齿轮路径严重偏心畸形（包围盒中心 `(11.5, 11.0)` vs 内圆 `(12, 12)`，齿半径在 `5.00–9.22` 间波动，[index.html](../../apps/muse/hub/index.html#L18)），与 `HubChrome` 正八齿齿轮风格冲突。
   - Web SVG（无 `vector-effect="non-scaling-stroke"`）、Qt `QPainter`、Unicode `←`/`♫`、CSS 边框三角 4 套图标语言混用，线宽在 `0.93px–1.6px` 间漂移。
4. **术语与文案规范化（对照 [CONTEXT.md](../../CONTEXT.md)）**：
   - 占位开发名 `"壁纸示例"` / `"挂件示例"` 与 `"极光夜咏"` / `"雨夜唱片店"` 割裂（修改时需同步更新 [HubChromeTests.cpp](../../apps/muse/tests/HubChromeTests.cpp#L79-L90)）。
   - [rain-glass/wallpaper.json](../../wallpapers/rain-glass/wallpaper.json#L191) 使用 `"玻璃前"` / `"玻璃后"`，与 [CONTEXT.md](../../CONTEXT.md#L114-L118) 定义的「玻璃表面频谱（Glass-surface Spectrum）」/「玻璃后频谱（Behind-glass Spectrum）」有偏差。
   - 跨包同名参数不统一：增益混用「响应强度 / 频谱灵敏度 / 频谱强度」，频带镜像混用 3 种写法，亮度混用百分比与无单位倍率；「分轨」与「声部分离」在 [AudioRuntime.cpp](../../apps/muse/AudioRuntime.cpp#L86-L131) 混用；`"WALLPAPER"` 8px 装饰英文孤立无对称。

---

## 四、应用图标与品牌识别全量审计（为什么当前图标显“low”）

### 4.1 图标引用全清单

| 位置 | 源码引用 | 现状与问题 |
| --- | --- | --- |
| 唯一二进制源 | [apps/muse/Muse.ico](../../apps/muse/Muse.ico) | 8,131 字节，commit `e05b2f7`（2026-11-24）引入，含 6 帧：`16/24/32/48/64/256`。**无矢量源、无生成脚本** |
| Windows EXE 资源 | [apps/muse/Muse.rc](../../apps/muse/Muse.rc#L1)、[CMakeLists.txt](../../apps/muse/CMakeLists.txt#L29) | 编入 `muse.exe` Win32 `RT_GROUP_ICON` #1，决定资源管理器与快捷方式外观 |
| Qt 资源与窗口图标 | [CMakeLists.txt](../../apps/muse/CMakeLists.txt#L36)、[App.cpp](../../apps/muse/App.cpp#L108) | 仅对 Hub 窗口设 `setWindowIcon(QIcon(":/muse/Muse.ico"))` |
| 系统托盘图标 | [App.cpp](../../apps/muse/App.cpp#L344) | 与主图标共用同一份 ICO，16px/24px 未针对浅/深任务栏独立优化 |
| **漏设窗口图标处** | [Main.cpp](../../apps/muse/Main.cpp)、[App.cpp](../../apps/muse/App.cpp#L433-L436) | 未调用 `QApplication::setWindowIcon()`；「muse 壁纸预览」窗口及未来对话框均无统一 Qt 图标 |
| Hub 标题栏品牌标 | [HubChrome.cpp](../../apps/muse/HubChrome.cpp#L262-L268) | 仅绘制 `18px` Bold Italic 青色文字 `"muse"`，**左侧无图形徽标** |
| Web Hub 内部符号 | [index.html](../../apps/muse/hub/index.html#L15-L17) | `#icon-audio` 为 **5 根**细线波形，`Muse.ico` 为 **4 根**粗柱，图形符号不统一 |

### 4.2 `Muse.ico` 像素级诊断

通过解码 `Muse.ico` 全部 6 帧 PNG（`PIL.IcoImagePlugin` + Alpha/RGB 统计），定位到视觉粗糙的 4 个根本原因：

1. **零抗锯齿（1-bit Alpha 锯齿）**：`256×256` 主帧全图仅存在 **2 个 Alpha 值（`0` 和 `255`）**，圆角外框与 4 根柱子边缘呈现明显像素阶梯锯齿。
2. **旧主题色系彻底脱节**：`256×256` 帧全图仅 **2 种平涂 RGB 色**——淡薰衣草紫底 `#B8C6FF` + 深靛蓝前景 `#222D59`（来自 2026-11-24 已淘汰的旧 Win32 靛蓝主题），与现行青蓝（`#00abc7` / `#32c3d8` / `#41d1e4`）+ 深海蓝灰（`#111b26` / `#182532`）界面完全割裂。
3. **小尺寸缩放伪影与缺帧**：`48/32/24px` 帧出现异常纯蓝/纯青边缘杂点（`[0,0,255]` / `[0,255,255]`），`24px` 柱宽分布为不均匀的 `2-2-1-2`，`16px` 帧 0px 边距贴边糊成一团，且**缺失 Windows 125% / 150% DPI 托盘与任务栏常用的 `20×20` 与 `40×40` 帧**。
4. **缺乏材质、层次与品牌独特性**：平涂淡紫方块配 4 根等粗竖条缺乏光影细节与辨识度，容易被误认为普通录音机/语音备忘录占位图标。

### 4.3 图标重建工程要求

新图标定稿后，建议按以下工程规范交付（而非再次放入不可维护的黑盒 `.ico`）：
- **保存母版源与生成脚本**：在仓库保留高分辨率主视觉源（矢量 SVG 或 `1024×1024` 透明底 PNG）及 `tools/` 下的多尺寸导出脚本，便于后续迭代。
- **完整多尺寸 ICO 帧集**：包含 `16 / 20 / 24 / 32 / 40 / 48 / 64 / 128 / 256` 共 9 帧 32-bit 带平滑 Alpha 抗锯齿 PNG 压缩帧；`16 / 20 / 24px` 托盘尺寸单独校验对比度与像素对齐。
- **全链路统一**：在 `Main.cpp` 调用 `QApplication::setWindowIcon(QIcon(":/muse/Muse.ico"))`，并在 `HubChrome` 左上角 `muse` 字标旁引入同源极简图形徽标，形成「EXE / 任务栏 ↔ 系统托盘 ↔ Hub 标题栏」一致的品牌识别。

---

## 五、分阶段落地路线与回归检查清单

### 阶段 1：Quick Wins 与高危止血（低风险、立竿见影）
- 修复明暗主题对比度（`.action` 深色深字、浅色 `--accent-text` / `--muted` / 控件边框）与隐藏/禁用状态辨识。
- 修复双列断点 `1100px → 960px`、折叠 `<details>` 圆角、隐藏首项顶边线、颜色大小写重置 Bug、挂件页主图标未切换、`#icon-settings` 畸形路径、窄屏 `#current-card` 宽限与自定义细滚动条。
- 修复 `HubChrome` `CaptionButton` `y=0, h=35`（消除底线断裂与右上角 5px 死区）、`WebSurface` 浅色启动黑闪、深色顶栏 `#14171f → #182532` 色温对齐、最大化唤回丢状态 Bug。
- 落地新版 `Muse.ico` 与 `QApplication::setWindowIcon`。

### 阶段 2：核心体验与信息架构升级
- 重构首页布局：去重导航与 3 处重复音频入口，左栏定宽（`≤ 320px`）+ `align-items: start` + 真实音频状态卡，右栏卡片补充悬浮快捷操作（启用/设置）并按需显示空态引导。
- 升级 `muse 设置`：居中布局、补齐「外观主题」「音频重连与 Stems 状态」「本地内容目录/刷新」「MCP Server 开关与状态」「开机自启跳转系统设置」与关闭到托盘首次气泡提示。
- 同步壁纸暂停状态（手动/全屏）到 Hub 与托盘 Tooltip；修复 `WidgetToolbar` 缺少退出编辑路径、跨屏飞回主屏、置顶三重闪烁及 `WidgetEditFrame` `leaveEvent` 残留。

### 阶段 3：长表单、Windows 原生质感与系统级打磨
- 参数页增加搜索、全部折叠/展开、单项重置、恢复默认确认/Undo、按包记录滚动与折叠态、原位更新避免 `replaceChildren()` 丢焦点、右对齐开关与对齐嵌套滑块左缘。
- 在 `platform/windows/` 接入 DWM 圆角与投影替代 `setMask`；`PopupStyle::icon()` 改为按需绘制 `QIconEngine` 完美支持 125%/175% DPI；扩展 [SettingsTreeTests.js](../../apps/muse/tests/SettingsTreeTests.js) 覆盖全部内置包。

> **测试联动提醒**：调整主题色 `--accent`（目前断言 `#00abc7`）、导航结构、默认包名称（`"壁纸示例"` / `"挂件示例"`）或托盘/工具栏动作数时，需同步核对并更新 [HubChromeTests.cpp](../../apps/muse/tests/HubChromeTests.cpp#L61-L95) 与 [MenuTests.cpp](../../apps/muse/tests/MenuTests.cpp#L104-L115)。
