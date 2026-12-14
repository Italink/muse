# 盛夏晴风 (`io.muse.summer-breeze`)

新海诚式盛夏正午晴空动态音频可视化壁纸包，内置单视频 4K 10-bit 无缝闭环底片（云幕抬升 + 左斜留白优化，人物 `1.000×` 与奔涌积云 `1.622×` 精准对齐）、全屏 WebGL2 体积光学着色器（44 层 3D 体积薄纱流光绸、薄膜干涉日华虹彩、22° 正午棱镜日晕、体积丁达尔光束与球差镜头散景）以及晴空极简时钟与单行逆光顺风溶散歌词。

## 视觉与着色器设计

- **4K 10-bit 抬云闭环底片**：`assets/summer-breeze-loop.webm`（`3840×2160`、24 fps、328 帧 / 13.67s、10-bit `yuv420p10le` VP9 Profile 2），按云幕抬升与左斜留白参数（`shiftY=8.0%`, `scaleY=0.80`, `shiftX=2.0%`, `leftClear=0.45`, `fadeY=0.52`, `fadeSoft=0.14`）及 4K 物理发丝去溢色重烘，在画面左侧打开宽阔纯净晴空画廊。
- **WebGL2 全屏体积光学着色器（`sky-shader.js`）**：
  - **日华彩云 · 流体光幕（`iridescent-veil`，默认）**：44 层 3D 螺旋扭转体积薄纱流光从女孩指尖逆风处自然生出、横贯左侧开阔晴空，自适应折皱厚度在掠射角度形成锐利丝绸焦散光折与薄膜干涉金/粉/青虹彩，内部随风闪烁亚像素水光微星，重拍绽开 22° 正午大气棱镜日晕；静音时柔和收拢为轻盈飘逸的高空薄绢并托起晴空时钟。
  - **晴空光瀑 · 棱镜焦散（`prism-caustics`）**：18 层体积流光焦散幕布 + 顺风穿堂光浪 + 下方夏日热浪水影倒影。
  - **极简晴光 · 纯体积光束（`sun-rays`）**：纯体积丁达尔光束与物理球差镜头散景，零频谱干扰。
- **歌词与晴空时钟**：居中无框剧场版排版，支持帧时钟确定性「逆光顺风溶散」切行与三档晴空时钟（静音/暂停时显示大字时钟、始终显示或关闭）。
- **宿主帧时钟与离线渲染**：声明 `capabilities: { frameClock: true, parallelSlice: true }`，着色器与歌词全程由宿主 `frame` 时钟驱动，离线模式经 WebCodecs `VideoDecoder`（`offline-video.js`）按时间轴精确解码。

## 本地预览

```powershell
python -m http.server 8767 --bind 127.0.0.1 --directory wallpapers/summer-breeze
```

- 默认流体光幕：`http://127.0.0.1:8767/index.html`
- 晴空光瀑棱镜焦散：`http://127.0.0.1:8767/index.html?spectrumStyle=prism-caustics`
- 静音晴空大字时钟：`http://127.0.0.1:8767/index.html?silent=1&empty=1`
- 始终显示时钟：`http://127.0.0.1:8767/index.html?clockMode=always`
