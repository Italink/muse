# 频谱辉光 Shader 方案核查

核查日期：2026-11-26。范围是透明 Desktop Widget 的 WebGL2 辉光；**全频谱本体作为输入，不做 luminance threshold 提取**。本次只做一手资料和源码核对，不修改生产代码、不启动可见浏览器或 Native 窗口，未完成这些方案在本项目中的视觉 A/B 或 GPU benchmark。

## 结论

**有比单尺度 Gaussian 加 exposure/gamma 更适合做细腻光晕的现成路线。推荐 CoD/Froyok 风格的多尺度 downsample–upsample，参考 pmndrs 的宽松许可实现，而不是直接复制 LearnOpenGL 示例。** 它可以同时保留贴近频谱边缘的紧致辉光与更宽、更柔的尾部；Dual Kawase 适合作为性能优先的备选。这里的“更适合”是基于滤波机制的工程判断，不是本项目已完成的画质排名。[Froyok 原文](https://www.froyok.fr/blog/2021-12-ue4-custom-bloom/)、[pmndrs MipmapBlurPass 源码](https://github.com/pmndrs/postprocessing/blob/main/src/passes/MipmapBlurPass.js)

## 三个候选

### 1. CoD mip pyramid / Froyok：效果优先

- LearnOpenGL 的 Physically Based Bloom 明确展示不依赖 threshold 的 full-source 路线：连续降采样，再逐层上采样；不是把一张极小纹理直接拉回原尺寸。教程采用 13-tap downsample 与 9-tap tent upsample。[教程](https://learnopengl.com/Guest-Articles/2022/Phys.-Based-Bloom)
- 原始技术出处是 Jorge Jimenez 的 SIGGRAPH 2014 CoD 课程；Froyok 的作者实现进一步讨论平滑衰减和去掉 threshold，并以线性插值重建各层，区别于不加约束地累加每层亮度。[作者发布页](https://www.iryoku.com/next-generation-post-processing-in-call-of-duty-advanced-warfare/)、[Froyok 实现说明](https://www.froyok.fr/blog/2021-12-ue4-custom-bloom/)
- 适合本项目的原因：细节层负责近处光边，低分辨率层负责远处扩散，层间重建能形成更连贯的 falloff；没有阈值就不会因为频谱颜色较暗而突然失去辉光。需要多次 framebuffer 切换与纹理存储，但宽光晕不必在全尺寸运行大 kernel。实际耗时待测。
- **授权边界**：当前 LearnOpenGL 的根 LICENSE 和 About 都写代码示例默认 **CC BY-NC 4.0**，没有核实到本例的商业使用例外。因此它适合学习机制，不作为可直接随本项目分发的 shader 源码来源；公开可读不等于 MIT。Froyok 文章也不能仅凭可访问就假定代码为宽松许可。[LearnOpenGL LICENSE](https://github.com/JoeyDeVries/LearnOpenGL/blob/master/LICENSE.md)、[About](https://learnopengl.com/About)

### 2. pmndrs BloomEffect + MipmapBlurPass：可借鉴的实现首选

- **确实可以完全跳过 luminance filtering**：设置 `effect.luminancePass.enabled = false` 后，`BloomEffect.update()` 直接执行 `mipmapBlurPass.render(renderer, inputBuffer)`；不是把 threshold 设成 0。应只把频谱层放进这个 inputBuffer，避免封面、歌词也发光。[BloomEffect 源码](https://github.com/pmndrs/postprocessing/blob/main/src/effects/BloomEffect.js#L368-L398)
- `MipmapBlurPass` 逐层减半，重建到半分辨率；downsample 是 13 次纹理采样，upsample 是 9 次 tent 采样再读取 1 次 supportBuffer，最终 `mix(baseColor, c, radius)`。因此其 `radius` 主要是各尺度的混合权重，不是 CSS pixel 半径，不能原样当成本项目的半径单位。[Pass](https://github.com/pmndrs/postprocessing/blob/main/src/passes/MipmapBlurPass.js)、[downsample shader](https://github.com/pmndrs/postprocessing/blob/main/src/materials/glsl/convolution.downsampling.frag)、[upsample shader](https://github.com/pmndrs/postprocessing/blob/main/src/materials/glsl/convolution.upsampling.frag)
- 禁用 luminancePass 后，MipmapBlurPass 仍由 `setSize(width, height)` 接收完整尺寸，其首层才减半。不能只调已标 deprecated 的 `resolutionScale` 就宣称改变了 mipmap 辉光分辨率。[BloomEffect 尺寸更新](https://github.com/pmndrs/postprocessing/blob/main/src/effects/BloomEffect.js#L408-L418)、[MipmapBlurPass 尺寸更新](https://github.com/pmndrs/postprocessing/blob/main/src/passes/MipmapBlurPass.js#L208-L227)
- 库依赖 three.js，不是一个可以直接粘贴到原生 WebGL2 的独立 shader；其 shader 还含 three 的 include。建议借鉴 filter、归一化重建和 pass graph，适配现有 renderer，不为了辉光整体引入 three.js。源码会过滤 RGBA，但这不等于默认 compositing 已适配透明桌面：BloomEffect 默认 SCREEN，强度会乘整个 vec4；SCREEN/ADD 的 alpha 使用 `max`，仍需核对输出 RGB 与 alpha 的一致性。[package.json](https://github.com/pmndrs/postprocessing/blob/main/package.json)、[bloom shader](https://github.com/pmndrs/postprocessing/blob/main/src/effects/glsl/bloom.frag)、[SCREEN](https://github.com/pmndrs/postprocessing/blob/main/src/effects/blending/glsl/screen.frag)、[ADD](https://github.com/pmndrs/postprocessing/blob/main/src/effects/blending/glsl/add.frag)
- **许可证是 zlib，不是 MIT**：允许商业使用、修改与再分发；不得冒称原创，修改版本应明确标记，源码分发不得删除或更改原许可声明。若借用 shader，需要保留相应 notice，并检查依赖部分的许可证。[LICENSE](https://github.com/pmndrs/postprocessing/blob/main/LICENSE.md)

### 3. Dual Kawase / Dual Filtering：性能备用

- 一手出处为 ARM 的 Marius Bjørge 在 SIGGRAPH 2015 的 Bandwidth-Efficient Rendering。原作者称其为 Dual filter：用不同 down/up kernel 替代同尺寸 ping-pong，原始 shader 是 **5-tap downsample、8-tap upsample**，利用 bilinear filtering。[ARM 课程页](https://developer.arm.com/community/arm-community-blogs/b/mobile-graphics-and-gaming-blog/posts/moving-mobile-graphics)、[原作者 Notes，PDF 第 20–21 页](https://community.arm.com/cfs-file/__key/communityserver-blogs-components-weblogfiles/00-00-00-20-66/siggraph2015_2D00_mmg_2D00_marius_2D00_notes.pdf)
- blur 本身不要求 threshold，完全可以输入完整频谱 RGBA。它的采样数较少，适合宽范围模糊；但不能仅凭 tap 数承诺更快多少，也不能保证所有半径下都比 Gaussian 或 CoD 更圆、更稳定。连续半径需要仔细设计采样距离与层数过渡，避免切换 mip 层时跳变。
- Dual 是高效 blur，不自动等于已调好的多尺度 Bloom。近场/远场比例和最后合成仍需设计；环形细线、尖峰和亚像素移动应重点检查方向性与闪烁。ARM PDF 是技术与原始采样证据，**本次未确认其片段存在可直接再分发的宽松软件许可证**；不直接复制无许可说明的演讲代码。

## 透明 WebGL2 的共同适配要求

以下是本项目的实现建议，尚未实施：

1. **颜色空间正确**：渐变颜色先转 linear RGB，blur 与能量合成在线性空间完成，最后才转换到显示编码；不要把 `pow()` 当作修复 falloff 的万能按钮。原生 WebGL2 需要移植 GLSL ES 3.00 的输入/输出声明和宿主绑定，不能直接复制桌面 GLSL 330 或 three.js include。[WebGL2 规范](https://registry.khronos.org/webgl/specs/latest/2.0/)
2. **保持透明契约**：本项目当前使用 `premultipliedAlpha:true`。blur 输入应为 premultiplied RGBA；透明区清零，不把 alpha 固定成 1。辉光会扩展到频谱本体之外，因此输出 alpha 也需要覆盖光晕，不能只保留原始几何 alpha。最终送进 compositor 的 premultiplied RGB 必须不大于 alpha；强度、tone mapping 和 alpha 推导应一起设计。[当前 renderer](../../widgets/now-playing/spectrum-gpu.js)、[Khronos alpha 约定](https://registry.khronos.org/webgl/specs/latest/1.0/#WEBGLCONTEXTATTRIBUTES)
3. **HDR 不是 WebGL2 自动赠送**：若需要 HDR 中间值，先查询 `EXT_color_buffer_float` 并检查 framebuffer completeness；该扩展使 `RGBA16F` 等格式可作为 render target。RGBA8 的中间累加会提前 clamp。优先考虑 half-float，缺扩展时退回归一化的 LDR 路线，不能伪装成 HDR；若选 32-bit float 并开启 fixed-function blending，还需确认 `EXT_float_blend`。[浮点 render target 规范](https://registry.khronos.org/webgl/extensions/EXT_color_buffer_float/)、[float blending 规范](https://registry.khronos.org/webgl/extensions/EXT_float_blend/)
4. **布局无关、边界有关**：先将横向、径向、双向生长与频带镜像都绘制为相同屏幕空间 source，再统一做辉光，不必给每种布局重写 filter。buffer/窗口应预留光晕 padding；半径、UV offset 按两轴实际尺寸换算，避免环形光晕因宽高比被拉伸。边缘要定义透明外部区域，不能让重复边缘采样拉出亮边。

## 为什么不是再加 exposure/gamma

单尺度 Gaussian 只有一组主要空间尺度；调亮度只能改变数值映射，不能增加独立的近场光边和远场尾部。多尺度可以分开组织这两部分，所以更有机会呈现“亮芯清晰、周围柔和”的质感。Gaussian 本身并不差，问题是单尺度与强非线性提亮难以同时兼顾紧致感和长尾。

**多尺度不保证不会白化。** 未归一化地叠加每层、强度过高、多个渐变颜色混合、最后 clamp，或 tone mapping 把各色通道同时推近 1，都可能使光晕发白。建议使用受控且归一化的层间混合，将锐利本体与柔光分开，保持内部强度预算；不能通过新增用户 exposure/gamma 控件来转移问题。[pmndrs 的层间 mix](https://github.com/pmndrs/postprocessing/blob/main/src/materials/glsl/convolution.upsampling.frag)、[Froyok 的 blending 讨论](https://www.froyok.fr/blog/2021-12-ue4-custom-bloom/)

## 本项目建议落点

- 效果只保留 **辉光强度**与**辉光半径**。半径映射到连续的多尺度权重/采样范围；内部 kernel、层数和色彩处理不必成为新效果控件。
- 性能控件继续保留 **辉光分辨率、帧率、DPR**；默认半分辨率指宽高各为 1/2，即首层面积约为全尺寸的 1/4，不是像素数减半。初版可试 4–5 层，受实际 buffer 尺寸与半径限制，属于建议而非实测最优值。
- 优先验证 **CoD/Froyok 多尺度 + pmndrs filter 参考 + 定制 premultiplied alpha 合成**；仅在实际 GPU cost 不满足预算时，再以 Dual Kawase 做质量/性能对照。
- 后续验收需在相同频谱输入、相同尺寸和强度基准下，对比单色/渐变、细线/宽柱、横向/径向、双向/镜像、静音及亚像素运动，并覆盖深浅桌面背景、窗口边缘和半径连续拖动。本次没有做这些视觉或性能测试。

源码链接中的 `main` / `master` 是核查当日分支内容，不是固定 commit；未来实施借用时应固定具体 revision，并保留对应许可证。
