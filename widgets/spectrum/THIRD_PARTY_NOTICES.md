# 第三方声明

`spectrum-gpu.js` 的 downsample / upsample 滤波核参考并修改自 pmndrs/postprocessing（zlib 许可）。这是 muse 的修改版本，不是上游原版；改动包括 GLSL ES 3.00、归一化权重、透明边界、linear RGB 输入转换、按逻辑尺寸调整层数与混合权重，以及桌面 premultiplied alpha 合成。不依赖 three.js。

- 上游： https://github.com/pmndrs/postprocessing
- 固定 revision： `a1f103559d15cf56cbcbb15d4373711b09418f3f`
- 参考文件： `src/materials/glsl/convolution.downsampling.frag`、`convolution.downsampling.vert`、`convolution.upsampling.frag`、`convolution.upsampling.vert`
- 算法说明： https://www.froyok.fr/blog/2021-12-ue4-custom-bloom/

## 上游原始许可（保留原文）

Copyright © 2015 Raoul van Rüschen

This software is provided 'as-is', without any express or implied warranty. In
no event will the authors be held liable for any damages arising from the use of
this software.

Permission is granted to anyone to use this software for any purpose, including
commercial applications, and to alter it and redistribute it freely, subject to
the following restrictions:

1. The origin of this software must not be misrepresented; you must not claim
   that you wrote the original software. If you use this software in a product,
   an acknowledgment in the product documentation would be appreciated but is
   not required.

2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.

3. This notice may not be removed or altered from any source distribution.
