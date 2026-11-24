# SCNet code / pretrained weights 许可来源

核查日期：2026-11-15。本目录的官方 SCNet standard 权重与格式转换模型按作者明确声明的 MIT License 记录；这是权重的直接声明，不是根据代码许可作推断。

- 官方代码 revision：`5d95bf96b19c3eede63248d171efeca8e3abb948`。
- 官方代码与 MIT 原文：https://github.com/starrytong/SCNet/blob/5d95bf96b19c3eede63248d171efeca8e3abb948/LICENSE 。本目录 `SCNet-LICENSE.txt` 为该文件的原样副本，copyright 为 `Copyright (c) 2024 starrytong`。
- 官方 standard checkpoint 来源：https://drive.google.com/file/d/1CdEIIqsoRfHn1SJ7rccPfyYioW3BlXcW/view ，由官方 README 链接。
- 本地 checkpoint 大小：42,434,545 bytes。
- SHA256：`f8aff3bc8dd816aad392800d9d69519add719a2fbd22550af6f8cb2138d25ff5`。
- 权重许可直接来源：https://github.com/starrytong/SCNet/issues/35#issuecomment-4999873539 。作者为仓库 OWNER `starrytong`，回复时间 `2026-07-17T06:52:01Z`；相关 API 字段快照在 `SCNet-WEIGHTS-LICENSE-SNAPSHOT.jsonl`。

作者原文：

> Hi, thank you for your kind words and for checking!
>
> I confirm that the released SCNet and SCNet-large pretrained weights are distributed under the MIT License, consistent with the source code. You are welcome to redistribute the original checkpoints and format-converted versions, including ONNX exports, as part of your MIT-licensed tool, with appropriate attribution.
>
> Thank you for supporting SCNet!

导出保持官方模型权重，前后 STFT / iSTFT 与标量 normalization 放在图外。内部 RFFT / IRFFT 使用固定实数 DFT 矩阵等价表达，该方法参考 `demixr/scnet-executorch@89f043bb939eb8726e9875d05e480b2a007fabc0`；其 MIT notice 已保留在导出脚本，原文副本为 `demixr-export-LICENSE`。

模型的 context、I/O、精确 padding、normalization、来源、图 hash 和数值 parity 在 `models/scnet-1.95.json` 与 `models/scnet-3.9.json`。本许可记录不代表短 context 听感或持续实时性能已经验证。
