# 26 项需求完成情况与证据汇总（U029，UX-12）

截至 1.0.0-rc.1（2026-12-08；首版 0.7.0-alpha.16，2026-10-31）。逐项明细、测试名与历史证据见 [TRACEABILITY.md](TRACEABILITY.md)，每一步的过程与失败记录见
[WORKLOG.md](WORKLOG.md)，现有功能的全量回归见 [REGRESSION.md](REGRESSION.md)。

**状态的含义**：“已完成（自动验证）”= 代码已实现，并由核心测试、应用自检（离屏、真实输入事件）和三个平台的 CI 验证；
**不等于**真实窗口、真机或外部软件中的验收——这些列在“待验收”一栏，由所有者完成（`docs/HUMAN-VERIFICATION.md`）。
“待合并”= PR 全部检查通过，等待所有者合并；本会话不能自行合并（仓库保护）。

## 汇总

| 状态 | 数量 | 需求 |
| --- | --- | --- |
| 已完成（自动验证） | 26 | UX-01…UX-12、FK-001…FK-014 |

## 逐项

| 需求 | 内容 | Unit · PR | 自动化证据（摘要） | 状态 | 待验收 / 阻塞 |
| --- | --- | --- | --- | --- | --- |
| UX-01 | 自动识别片数开关 | U011 · #13 已合并 | 核心 `Detection.AutomaticCountHasNoCountWarning` 等；自检 UX-01 17 项（鼠标、混合扫描件、保存重开） | 已完成（自动验证） | 真实窗口 HV-02/03 |
| UX-02 | 内外框精度；纯画面导出 | U010 · #12、U012 · #14 已合并 | 真实扫描真值门槛 G1–G6（`realeval_fixture`）；`Detection.WhitePrintOnWhiteLidExcludesTheShadowBand` 等；自检导出默认拉正 | 已完成（自动验证） | 1200/1600 DPI 真实扫描 HV-01 |
| UX-03 | Shift 切换与规则形状 | U013 · #15 已合并 | 核心 `Edit.*`；自检 UX-03 30 余项（真实按键与拖动） | 已完成（自动验证） | 真实窗口手感 HV-02/03 |
| UX-04 | 整张扫描件旋转 | U014 · #16 已合并 | 核心 `ScanRotation.*`；自检 UX-04 14 项（四个方向、导出/回导逐像素、SHA-256） | 已完成（自动验证） | 真实窗口 |
| UX-05 | 图库首页与图库内审阅 | U018 · #32；U019 · #33；U020 · #34 | 核心 `Library.*` 24 项、`LibraryView.*` 5 项；自检“U018 …”10 项、“U019 …”7 项、“U020 …”10 项 | 已完成（自动验证） | 网络文件夹与两台电脑共用（HV-10）；100 扫描件内存实测（HV-05） |
| UX-06 | 两个工作区与顶部工具栏 | U021 第 1 部分 · #25；U019 · #33（切换）；U020 · #34（共享选择）；U021 第 2 部分 · #35 | 自检 `runToolbar`（16 种窗口/栏宽组合不出界、不重叠，步骤提示）；“U019 G and D …”；“U020 … G returns to the grid with the same print selected”；“U021 …”3 项（A1 全流程、切换保持缩放/位置/选择/未保存/任务、管理入口） | 已完成（自动验证） | 真实窗口 HV-02/03/07 |
| UX-07 | 回导修复、取消必需侧车 | U003–U007 · #5–#9 已合并 | `ExportRecords.*`、`RelinkV2.*`；自检回导与场景 `relink` | 已完成（自动验证） | Photoshop/Lightroom 往返 HV-06 |
| UX-08 | 自然融合蒙版默认值 | U015 · #17 已合并 | `NaturalBlend.*`、`MaskChoice.*`；`fkcli maskeval` 真实扫描 7 张；自检 UX-08 | 已完成（自动验证） | 100 %/200 % 目视 |
| UX-09 | 数值拖动与双击输入 | U016 · #18 已合并 | 自检 UX-09 10 项（真实鼠标/键盘，1× 与 2×） | 已完成（自动验证） | 真实触控板 |
| UX-10 | 边缘折叠条与全宽底部导航 | U022 · #24 待合并 | 自检 `runLayout` 14 项 | 已完成（自动验证） | 真实窗口 |
| UX-11 | 简化应用图标 | U023 · #22 待合并 | `tools/check-icons.py`（CI） | 已完成（自动验证） | 任务栏/Dock 图标缓存 |
| UX-12 | 工作日志、完成总结、使用指南 | 每个 Unit；U029 · 待开 PR | 本文件；`tools/check-guide.py`（每个快捷键都在指南中）；`tools/freeze-regression.py`（冻结清单 81 项都有证据）；`tools/check-claims.py` | 已完成（自动验证） | 所有者通读使用指南 |
| FK-001 | 未保存工程切换保护 | U008 · #10 已合并 | 自检 FK-001 5 项 | 已完成（自动验证） | 关闭窗口时的询问 HV-02/03 |
| FK-002 | 回链旋转传递到合成 | U005 · #7 已合并 | `RelinkTransform.*`；自检 FK-002 5 项 | 已完成（自动验证） | — |
| FK-003 | 缺失 ICC 解释与持久化 | U006 · #8 已合并 | `GradedProfile.*`；自检 FK-003 4 项 | 已完成（自动验证） | 外部软件 |
| FK-004 | 隐私预设覆盖 XMP 作者 | U009 · #11 已合并 | `Privacy.*`；自检 FK-004 2 项 | 已完成（自动验证） | 外部软件读取 |
| FK-005 | 统一内存预算与缓存生命周期 | U017 · #19 已合并 | `CacheLedger.*`；自检 FK-005 9 项；CI 批量测量 | 已完成（自动验证） | 8/16 GB 真机 HV-05 |
| FK-006 | 异步代次、取消与失败状态 | U002、U017 · #4、#19 已合并 | 自检 TS1–TS4、FK-005 取消与预留 | 已完成（自动验证） | — |
| FK-007 | 源文件与调色图变更校验 | U007 · #9 已合并 | `SourceIdentity.*`；自检 FK-007 6 项 | 已完成（自动验证） | — |
| FK-008 | 备份恢复与可重现工程 | U008 · #10 已合并；U018 · #32 | `DataProtection.*`；自检 FK-008 6 项；图库：`Library.ADamagedCatalogIsRestored…`、`Library.TheMostRecentlySavedCopyIsOfferedFirst`、`Library.AFailedImportLeavesNothingBehind`，自检“U018 a damaged catalog …”“U018 unsaved work of a library …” | 已完成（自动验证） | — |
| FK-009 | 文字与真实窗口验收 | U024 · #26 待合并 | 自检 `runTextLayout`（中英文、1×/1.5×/2×、三个平台） | 已完成（自动验证） | 真实窗口 HV-07 |
| FK-010 | 真实输出计划驱动无损提示 | U010 · #12 已合并 | `ExportPlan.*`；自检 FK-010 | 已完成（自动验证） | — |
| FK-011 | 多显示器色彩与灰度预览一致 | U025 · #21 待合并 | 场景 `miniswhite`；自检 `runDisplayProfile` 8 项 | 已完成（自动验证） | 真实双屏、热插拔、色度计 HV-04 |
| FK-012 | DNG 与外部软件互操作 | U026 · #23 待合并 | LibRaw 独立解码（CI）；`TiffRead.LinearDngIsRefusedWithGuidance` | 已完成（自动验证） | Adobe/Capture One 打开 HV-06；DNG 回导不支持（所有者 2026-11-12 确认） |
| FK-013 | 实现、文档与测试契约一致 | U027 · #27 待合并 | `tools/check-claims.py`；`ApiContract.*`；结果分开计数 | 已完成（自动验证） | — |
| FK-014 | 版本冻结与可追溯发行包 | U028 · #28 待合并 | `tools/release/check-package.py`；安装/升级/回退/卸载（CI 运行器）；DMG 检查；`Compat.*` | 已完成（自动验证） | 干净真机安装 HV-08/09；签名与公证在最终发布时做（所有者 2026-11-12） |

## 发布

按所有者 2026-10-30 的要求，全部任务完成后统一打包发布。26 项自 0.8.0-alpha.4 起全部完成（自动验证）；所有者 2026-11-12
要求先拿到 Windows 与 macOS 的下载文件做实际测试；2026-12-08 要求把全部 PR 合成一个版本再验收：#34、#35 合并后，
`main` 以 1.0.0-rc.1 发布为 GitHub 预发布版（DMG、安装版、ZIP，发布工作流在 CI 运行器上安装、升级、回退、卸载并运行自检），
所有者用它做真机验收（HV-01…HV-10）。验收通过后发布 1.0.0，签名与公证在那时进行。
