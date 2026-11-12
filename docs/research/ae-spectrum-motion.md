# AE 频谱本体运动：多频段、共享控制与谱形重构

原型与实验脚本已从当前构建移除；本页相关源码和命令对应[清理前快照](https://github.com/Italink/SpectrumEngine/tree/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e)。当前入口与迁移见[仓库清理](../design/repository-cleanup.md)。

研究日期：2026-11-11。本文补充[总研究](realtime-audio-visualization.md)，专门回答“AE 的效果是否不只是单个柱子上下平滑”。**公开的一手实现证明，确实还包括多份分频谱、共同幅度控制、频率坐标重排，以及对整个谱图的几何加工。**这些因素会改变频谱本体，不能统一归入每柱 attack/release。

用户已明确[目标视频](https://www.bilibili.com/video/BV1nuUnBmEXx/)前 6 秒的**左上成簇宽峰柱列**。本轮已取得该公开视频的 720p 版本，查看前 6 秒按 0.25 秒间隔提取的画面，并核对后续教程的参数面板；尚未取得 AE 工程、执行 AE 重渲染或完成逐拍音画对齐测量。因此，目标片段观察、教程可见设置与其他作品的制作方法在下文分别记录。

## 0. 指定视频：先分清看到了什么

来源：[《AE简单的音频频谱效果》BV1nuUnBmEXx][target-video]，时长 58 秒。用户关注左上，其他三种样式仅用于辨别，不能把四种效果的机制混为一项。

![目标视频约 3 秒：左上为用户选定的成簇宽峰柱列，保留原作者水印](figures/ae-reference-bv1nuUnBmEXx-3s.png)

### 0.1 直接可见的谱形

- 左上是单侧柱列。相邻柱形成连续的宽峰轮廓，中间有局部峰顶和两侧肩部；不同位置的峰高、峰宽会变化。
- 这与把所有柱统一复制为同一包络不同。应解释的是**局部频率区域的相关起落、峰形与强弱对比**。
- 右上是较细的尖峰连线，右下是基线两侧的细柱，左下包含点状尾迹。其空间形状与左上不同，不将其混作同一种回落算法。
- 这些抽帧不足以确定是否过冲/反弹、真实起跳时间、端到端延迟或 BPM。尤其不能仅凭峰有圆滑肩部就称为时间弹簧。

### 0.2 同一视频后半段确实展示的操作

| 视频时间 | 可核对的制作内容 | 证据边界 |
| --- | --- | --- |
| 约 22–26 秒 | 原生 Audio Spectrum 中调节频率范围、bands 和 Maximum Height | 数字仍在编辑，取约 26 秒以后较稳定的画面记录 |
| 约 26 秒 | Start Frequency 20 Hz、End Frequency 约 1.9 kHz、116 bands、Maximum Height 1440、Audio Duration 90 ms、Offset 0 ms、Thickness 3、Softness 50% | 结束频率末位受 720p 压缩影响，保留约值；窗跨度不等于系统延迟 |
| 约 26–32 秒 | Digital 显示及 A/B/A&B 侧向选项切换 | 侧向改变是几何显示，不能当作新的音频事件 |
| 约 34 秒 | 将显示切成 Analog Lines，出现连贯尖峰轮廓 | 证明同一效果可改变画法；不证明内部时间响应变化 |
| 约 36–40 秒 | 复制多个谱层，合成同时出现线和柱 | 当前选中层仍显示 Digital，不能把所有副本统一描述为 Analog Lines |
| 约 44–54 秒 | 绘制 Mask，把 Path 改为 Mask 1，使谱沿直线或圆形路径分布 | 约 48 秒的 Polar Path 复选框未勾选；这里证据是沿 Mask Path 绘制 |

[26 秒参数面板原始局部](figures/ae-reference-bv1nuUnBmEXx-controls-26s.png)。视频中旁边一直可见 Motion 4 easing 面板，但这些画面没有显示 easing 被应用到频谱属性，不能据此归因。

**后半段是原生效果的通用制作演示，不足以逐项证明前 6 秒左上成品的完整处理链。**目前没有证据把其他 JSX 的共同音量调制、spring、onset、BPM 或噪声形变归到这个特定样例上。

### 0.3 这条参照改变了下一轮比较重点

应首先固定一个接近该制作范围的窄频段和较密柱列，再独立检查以下因素：

1. **幅度映射**：比较 linear magnitude、power 与 dB；观察弱成分是否被压低、强峰是否形成明显力度对比，而非仅统一提高增益。
2. **频率方向的峰形**：比较分带/重采样、邻频加权平均与邻峰传播的核宽，观察峰顶、肩部和谷底能否形成与目标相似的局部结构。
3. **时间响应**：在前两项相同后比较起跳与回落，判断宽峰本身的同步变化能解释多少动感，再评估是否需要额外的重音包络。

这是实验设计。视频尚未公开 AE 的频率响应核和幅度传递函数，不能把窄频段、高度参数或某个候选 kernel 单独宣布为宽峰成因。首轮原型的 dB 映射与 40–16000 Hz / 48-band 布局，没有控制住这些差异；第二轮已增加相关对照，见第 10 节。

抽帧方法、原视频 SHA-256 与保留帧时间见[取证记录](figures/ae-reference-bv1nuUnBmEXx-provenance.json)。原视频及其他完整帧保存在 ignored 的 `build/research/ae-reference-bv1nuUnBmEXx/`，未作为实现代码的一部分。

## 1. 证据如何分级

| 材料 | 本轮实际查看的内容 | 可以确认到哪一步 |
| --- | --- | --- |
| Adobe Audio Spectrum 官方文档 | 参数及输入限制 | 原生效果公开的行为；不能恢复未公开 FFT 与标度实现 |
| 用户指定的 B 站视频 | 前 6 秒抽帧与后续 AE 参数面板 | 可见峰形与教程操作；不能确认成品完整工程和未公开内部算法 |
| justixas-git 的 Audio Visualisation JSX | 固定 commit 的全部脚本 | 四份谱的参数和共同高度控制链；未经 AE 运行验证 |
| Rocket Powered Milk Truck 的实际作品说明 | 作者正文与作者回复 | 作者如何重建 128-band 谱线及 bake 数据；无完整表达式或工程 |
| Noble Desktop、izen、RizatGraphics 教程 | 作者的参数步骤或录制讲稿 | 明确作用于谱本体的效果链；未经本机重渲染 |
| Boris Beat Reactor、Audio Visualizer 手册 | 官方参数语义 | 可用的选频、组合、邻频平滑及几何控制；未测内部数值实现 |
| FreqReact 官网及 visualizer 列表 | 功能名和作者模板入口 | 后续可检查的资源；不足以证明某个模板的柱高算法 |

下文将源码事实、作者陈述、官方功能与待验证推导分别说明。图层 squash/stretch、背景粒子和镜头运动不作为谱本体证据。

## 2. 原生 Audio Spectrum 公开了什么

Adobe 公开的相关控制包括：Start/End Frequency 与 Frequency Bands；Maximum Height；Audio Duration、Audio Offset 与 Duration Averaging；Mask Path、Polar Path 及显示样式。Softness 是羽化/模糊，不能据名称把它当作每柱时间滤波。[Adobe Generate effects][adobe-spectrum]

一个容易漏掉的输入条件是：Audio Spectrum 默认使用未经过 time-remapping、effects、stretch、levels 的源音频；要让这些处理进入分析，应先 precompose 音频层。因此，“音频层上放了 EQ”与“谱实际分析了 EQ 后的音频”需要分开核对。[Adobe Generate effects][adobe-spectrum]

该文档没有给出精确 FFT 窗、hop、频带边界公式、窗增益补偿、完整幅度传递函数或时间平均核。也没有公开说明内置 BPM、onset、spring 或跨柱动力学。不能把第三方教程的参数或自制表达式当成 AE 原生内部机制。

## 3. 有完整源码的例子：多份谱共同受音量调制

核对仓库：`justixas-git/after-effects-audio-visualizer-script`，固定 commit `56a6db308aa9b78ac1422ca1ca28402d643dc72e`。作者将其定位为学术项目中的 tooling/code sample，而非完成的终端产品。[README][jsx-readme]

### 3.1 先区分谱细节与共同高度控制

脚本导入音乐，调用 Convert Audio to Keyframes，取得 `Main Amplitude / Both Channels`；另外建立四个 Audio Spectrum 实例。[JSX L82–125][jsx-height]

| 谱层 | 频率范围 | bands | Maximum Height 的控制 |
| --- | --- | ---: | --- |
| AS Bass | 20–250 Hz | 22 | `linear(A, 0, 20, 100, 1500)` |
| AS Mid | 250–2000 Hz | 22 | `linear(A, 0, 20, 200, 2500)` |
| AS Treb | 2000–10000 Hz | 22 | `linear(A, 0, 20, 300, 5500)` |
| AS Special | 300–5000 Hz | 66 | `linear(A, 0, 20, 300, 5500)` |

这里 `A` 全部来自同一个 Main Amplitude。各实例仍有自己的频谱细节，同时它们的显示高度尺度又由共同音量控制。这是**共同控制量调制多份谱**的直接源码证据，超出了每柱独立 smoothing。

AE 的 `linear` 在输入低于/高于区间时返回端点值，所以上表不是无限外推的增益。[Adobe Expression language][adobe-expression] 概念上可把这一做法写成：

~~~text
displayHeight(group, band, time)
    = spectrumDetail(group, band, time) × heightScale(group, A(time))
~~~

这是解释结构的抽象式，不是从 Adobe 源码恢复出的精确传递函数。脚本使用音量关键帧，没有实现 onset detector、BPM tracker 或 spring。

### 3.2 哪些外观不能混进这个结论

脚本在 spectrum layers 上继续添加 Polar Coordinates、Glow、Directional Blur，其中 Blur Length 也由 Main Amplitude 映射。[JSX L128–139][jsx-post] 这些是输出图形加工，不能自动解释成新的音频节奏提取。

后面的 Ripple 与 Turbulent Displace 则加在独立 `Ellipse` 上，**没有加在四份 Audio Spectrum 上**。[JSX L171–216][jsx-ellipse] 它们不能证明该脚本的谱线本体拥有噪声形变或弹簧。

脚本还对 `AS Bass` 视觉 solid 再调用 Convert Audio to Keyframes，并命名为 `Bass Amplitude`，但没有构建带通后的音频或相应 precomp。[JSX L162–169][jsx-bass] 仅凭命名不能认定它正确提取了低频包络；该段实际生成什么仍需在 AE 验证。源码中也没有动态频率范围或 Frequency symmetry 控制。

此脚本还依赖 AE CS6 菜单 command ID 与硬编码 audio-layer index。静态阅读可确认上述表达式连接，不能替代对当前 AE 版本实际输出的验证。[JSX L86–89][jsx-keyframes]、[L221–225][jsx-routing]

## 4. 实际作品：从原生谱取样，重建 shape-layer points

Rocket Powered Milk Truck 的创作者以 `u/RcktPwrdMlkTrck` 发布了工作室 reel 的制作说明：[原作者帖子][rpm-author]。作者明确描述：

1. 用 Audio Spectrum 生成分析图像，再通过 `sampleImage` 读取 alpha，得到 128 bands 的幅度数据。
2. 将 x 轴位置重新映射到 log frequency，之后驱动 shape-layer points。
3. 为了追求视觉冲击保留 linear amplitude；这是一项作者选择，不是“对数幅度永远更差”的实验结论。

这说明创作者会把“原生谱图”当成中间数据，再自行构造谱本体；最终谱线不必等同于内置效果的原始画法。`sampleImage` 的采样区域、alpha/RGB 选择和采样前的图像处理也需要核对，不能直接视为未经标度的 FFT 数据。Adobe 确认此 API 返回区域颜色与 alpha 的采样结果，并可选择 masks/effects 前后。[Adobe Expression language][adobe-expression]

作者还说明，在 32-bpc 环境完成采样后，把 128 层表达式 bake 为 keyframes，再切回 8-bpc 继续制作。[作者回复][rpm-author] 这是离线缓存/制作流程的直接证据。帖子没有提供完整 expression、采样标定或 AE 工程；本文未能重现其数值管线，也不能据作者观察断言 Adobe 所有版本的 FFT 内部频率分布。

该作品的 Particle Playground “打印/回声”是另一层表现。这里作为核心证据的是 128-band 数据到 shape points 的重建，而不是粒子尾迹。

## 5. 多份谱与谱图加工：创作者公开的具体做法

### 5.1 同一音轨建立不同职责的多份谱

Tziporah Zions 在 Noble Desktop 的教程建立内、外两份 circular spectrum，并另外创建 1–150 Hz 的 Analog Lines 谱层；内外层的 Maximum Height、显示方式、scale 和父子关系分别设置。[作者教程][noble-spectrum]

这证明“同一声音产生多份不同频率范围/显示尺度的谱”是实际制作路径。它不表示各层自动对应独立乐器，也不证明所有层的时间响应不同。教程中的旋转是额外 keyframes/parenting，不能当成音频驱动的频带联动。

### 5.2 对谱图做整形后才变成环形

izen 发布了自己录制教程的完整讲稿：选 240–1200 Hz、120 bands 与较高 Maximum Height，随后把 **Mosaic → Find Edges/Colorama → Rectangular to Polar** 作用于生成的谱图，再加光效。[作者讲稿][izen-spectrum]

这里 Mosaic 直接改变谱图的空间粒度，极坐标映射改变频率索引与屏幕几何的关系。它们会改变谱本体的外观，不是单个频带跨时间滤波。作者将窄频段选择描述为突出旋律的制作目标；这不是可靠的旋律/乐器分离算法。讲稿末尾提到的音频驱动 noise 没有完整公开连接，本文不把它升级为已核对的谱线噪声运动算法。

RizatGraphics 的教程也在 Audio Spectrum 后明确加入 Minimax 与 Venetian Blinds，修改的是谱图的形态和分段样式。[作者教程][rizat-spectrum] 这可以解释“同一组频带值为何画成不同的柱线”，但没有证明回落或节奏检测改变。

### 5.3 把谱图转为控制数据，而非保留原画法

Filip Vandueren 的公开制作答复给出 8-band 白色谱柱、Mosaic 8×1，再用 `sampleImage` 提取每组灰度的具体步骤，并指出 Levels/Curves 可重映射控制曲线。[作者答复][cow-bands] 它是可复核的操作说明，没有完整项目；结合第 4 节实际作品，可以确认 AE 存在“谱图 → 分组控制数据 → 自定义几何”的实践。它不证明内置每柱拥有共同弹簧。

## 6. 插件公开的跨频带与几何控制

### 6.1 Beat Reactor：选频、组合与时间响应是独立阶段

Boris 的官方流程先在频谱图上放 Samplers 选择声音事件，再配置输出并生成 keyframes，最后连接到目标属性。它公开支持多 sampler 输出组合、Add/Multiply 既有值、Min/Max 选择；Smoothness 明确定义为对**相邻频带**求平均，而 Falloff/Time 处理事件后的时间曲线。[Beat Reactor 官方手册][boris-beat]

因此，“平滑”在 AE 工具里也可能指频率方向的相关性，不能一律译作单柱 release。手册说明这些输出可连到不同参数，但没有给出一个特定频谱作品如何连接的工程；从这个功能集合不能推导出用户目标谱线的算法。

### 6.2 Audio Visualizer：谱形频率权重与几何变换

BCC+ Audio Visualizer 的 Frequency Tuning 可分别调整 sub-bass/bass/mid/treble 的 sensitivity，并提供频率上下限。它还有 Mirror、Polar Warp，以及位于这些效果之前的 Pre Transform 和之后的 Global Transform。[Audio Visualizer 官方手册][boris-visualizer]

这是一手产品文档中“分析/频带权重 → 图形生成 → 分阶段整谱变换”的直接功能证据。**文档中同名 Smoothness 的描述没有 Beat Reactor 那样明确，不能把两款插件的具体算法互相代入。**Peak Hold 则有独立 peak dot/falloff，仍需与柱体运动分开。

### 6.3 FreqReact 的证据到哪里为止

FreqReact 官网列出 Pulse、Oscillate、Elastic、Trigger 等 Reactors，并允许映射到 AE properties；其 visualizer 页提供作者模板与视频入口。[FreqReact][freqreact]、[Visualizers][freqreact-visualizers] 这些名称值得作为后续工程检查线索，但本轮没有读取模板内部的柱高表达式，不能因此声称它对频谱本体使用了某种 spring、跨柱传播或 BPM。

## 7. 离线制作能做什么，哪些不能直接搬到实时

目前有明确依据的离线能力包括：

- Adobe Convert Audio to Keyframes 分析 work area 并生成 amplitude sliders；Convert Expression to Keyframes 可 bake 表达式结果。[Adobe animation tools][adobe-keyframes]、[Adobe keyframe assistant][adobe-bake]
- Rocket Powered Milk Truck 作者明确使用了上述 bake 流程。[作者说明][rpm-author]
- Beat Reactor 的 Delay 支持负值，官方明确说这会让生成的 keyframes 领先音频事件；正值则落后。[官方手册][boris-beat]
- izen 的实际教程将 Audio Duration 设为 240 ms，并把 Audio Offset 设为 −240 ms。[作者讲稿][izen-spectrum] 这是该作者的设置，不能据此确定原生分析窗究竟以何时为中心，或宣称任意 Duration 都应配同值负 offset。

这些证据支持把**时间对齐与离线输出**单独检查；它们没有证明用户目标片段使用了前视或手工逐拍修正。生成 keyframes 也不等于手工修改过 keyframes。对于只能读取当前与过去音频的实时输入，未来事件无法靠负时间戳或提前绘制恢复；若候选依赖未来数据，应明确所需等待，或另作可测的预测假设。

## 8. 与首轮 Qt 原型的具体差距

本节以首轮 `cee9868` 为基线记录研究时发现的差距。它已经包含每柱时间响应、邻柱传播、共享重音与欠阻尼运动，**不能概括成“只有单柱平滑”**。但它覆盖的因素与上述 AE 做法并不相同：

| 因素 | 首轮原型已实现 | 新证据指出仍缺的对照 |
| --- | --- | --- |
| 幅度传递函数 | 所有行先用同一功率聚合，转 dB，再将 −64…−8 映射到 0…1 | linear magnitude、linear power、dB 的视觉映射应分别比较，且匹配合理显示尺度 |
| 局部关联 | 第 5 行使用固定输入的邻峰传播 | 与邻频平均、重新采样等不同空间相关方法分开比较 |
| 共同运动 | 第 6/7 行已有 shared accent envelope；第 7 行有速度状态的欠阻尼响应 | 原生谱细节乘共同 amplitude scale，与当前 shape-normalization/混合目标应分开比较 |
| 分频职责 | 一套 48-band 频谱服务所有行 | 多份独立频率范围、band 数、组增益及高度尺度；独立分组控制量 |
| 几何 | 各候选统一画法，便于时间响应比较 | shape points 重建、频率坐标重排、空间整形等谱本体对照 |

源码依据为 `cee9868` 的 MotionAnalyser.cpp L118–125、L142–182；[当前文件](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/MotionAnalyser.cpp)已扩展第二轮实验，不应将旧行号直接套用。

首轮共同目标具体为：

~~~text
shape[i] = 0.22 + 0.78*levels[i]/maxLevel
target[i] = ((1-coupling)*levels[i]
          + coupling*shape[i]*(0.10+0.90*accentEnvelope))*gate
~~~

这已能把全局重音混入各柱，且会重塑相对高度。它与第 3 节“各组保持自身谱细节，由 amplitude 改 Maximum Height”并不等价；首轮七行无法独立回答两种结构哪一种更贴近目标。尤其首轮所有行共用 dB 映射，不能通过该对照判断 linear amplitude 是否更有冲击。

首轮代码的 log 频带坐标与功率聚合也不等于作者对原生谱图作 log-x 重排的完整管线：分析端分带、图像取样、几何坐标重排是三种不同操作，应分别核对。

## 9. 从证据收束出的下一组研究问题

下一轮应优先解释这些独立因素，而不是继续只增加 release 曲线：

1. **标度是否主导差距**：固定音频、频率范围和几何，比较幅度/功率/dB，并记录 clipping 与低电平细节。
2. **共同控制应如何进入谱**：保持同一谱细节，比较共同 amplitude scale、当前 shared accent target，以及分频组各自的控制量。
3. **谱形是否需要先重构**：分开比较频带重排、邻频平均/峰传播、shape points 插值与栅格整形；不要把它们和时间响应同时换掉。
4. **是否需要多份职责不同的谱**：同曲比较宽频谱与多份窄频谱，固定总体视觉尺寸和独立可核对的组增益。

这些是由一手实现支持的实验方向，尚非通过验收的方案。对已指定的左上宽峰，应按第 0 节优先比较幅度标度与频率方向峰形；其他作品的共同控制、几何加工只保留为候选。若获得目标 AE 工程或原音乐，应沿“音频输入/预处理 → 分带与标度 → 控制量 → 谱本体几何 → 时间对齐”逐段对账。

## 10. 第二轮已经实现的控制实验

用户确认左上宽峰参照后，第二轮原型默认提供 20–1900 Hz、116 柱和 4096 点 Hann 窗。频率范围、线性/log 坐标与柱数均可切换。这是参照约束下的实验布局，不是恢复出的 AE 内部参数。

同一带内积分功率分别映射为 dB、linear magnitude 和 linear power，再比较 Gaussian 加权平均、保峰最大包络及峰谷阈值/幂映射。前六行固定相同起跳/回落，第七行才增加共同重音尺度，因此能分辨幅度标度、频率峰形与共同控制的作用。方法及参数定义见[原型说明](https://github.com/Italink/SpectrumEngine/blob/a38de3ce71ef12f4610f02fe5b1fd16cb4b4a45e/Demo/SpectrumMotionPrototype/README.md)。

已记录的数值检查包括：关闭电平适应的单音在 −6 dB 显示增益下，幅度高度比约 0.501187、功率高度比约 0.251189；Gaussian 保峰包络的 σ 从 0.5 调到 6 柱时，半高宽从 2 增到 15 柱，而峰高同为约 0.420938。这些检查只验证实现中“改宽度”和“改高度”是可区分的变量，没有证明 Gaussian 就是目标 AE 的算法。

完整检查数据见 [JSON](experiments/spectrum-motion-iteration2-results.json)。原片静态帧已嵌入界面并标明“非同曲对照”；真实多风格音乐的同曲观感和端到端音画偏移仍待验收。

## 一手来源

[target-video]: https://www.bilibili.com/video/BV1nuUnBmEXx/
[adobe-spectrum]: https://helpx.adobe.com/after-effects/desktop/apply-effects-and-animation-presets/list-of-effects/generate-effects.html
[adobe-expression]: https://helpx.adobe.com/after-effects/desktop/work-with-expressions/expression-language-reference/expression-language-reference.html
[adobe-keyframes]: https://helpx.adobe.com/after-effects/desktop/animate-in-after-effects/assorted-animation-tools/assorted-animation-tools.html
[adobe-bake]: https://helpx.adobe.com/after-effects/desktop/animate-in-after-effects/animation-keyframes/setting-selecting-deleting-keyframes.html
[jsx-readme]: https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/README.md
[jsx-height]: https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/Audio_Visualisation.jsx#L82-L125
[jsx-keyframes]: https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/Audio_Visualisation.jsx#L86-L89
[jsx-post]: https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/Audio_Visualisation.jsx#L128-L139
[jsx-ellipse]: https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/Audio_Visualisation.jsx#L171-L216
[jsx-bass]: https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/Audio_Visualisation.jsx#L162-L169
[jsx-routing]: https://github.com/justixas-git/after-effects-audio-visualizer-script/blob/56a6db308aa9b78ac1422ca1ca28402d643dc72e/Audio_Visualisation.jsx#L221-L225
[rpm-author]: https://www.reddit.com/r/AfterEffects/comments/1lcrtbj/finally_made_the_audio_spectrum_effect_behave_and/
[noble-spectrum]: https://www.nobledesktop.com/learn/after-effects/audio-spectrum
[izen-spectrum]: https://izenmeme.wordpress.com/2017/07/25/how2inae-audio-spectrum/
[rizat-spectrum]: https://riztagar.com/create-a-simple-audio-spectrum-in-after-effects/
[cow-bands]: https://creativecow.net/forums/thread/getting-height-of-different-bands-in-audio-spectru/
[boris-beat]: https://borisfx.com/documentation/continuum/bcc-beat-reactor/
[boris-visualizer]: https://borisfx.com/documentation/continuum/bcc-audio-visualizer/
[freqreact]: https://freqreact.com/
[freqreact-visualizers]: https://freqreact.com/visualizers
