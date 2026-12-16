# PDF 打印工作台 (pdfprintws2)

Mswrite 内置的专业 PDF 打印模块(独立窗口,从 PDF 阅读器工具栏「打印」或 Ctrl+P 唤起)。
纯 C++/Qt Widgets 实现,无 WebView;GDI 直连系统打印队列,状态全部真实。

## 入口

- 主程序:PDF 标签页右下「打印」按钮 / Ctrl+P → 独立工作台窗口
- 开发调试:`PdfPrintWorkspaceApp.exe <pdf路径>`(同一模块的独立运行入口)
- 拖拽 PDF 到窗口即可打开;右上角「深色/浅色」切换主题(持久化)

## 结构

| 文件 | 职责 |
| --- | --- |
| PrintWorkspace | 编排:文档生命周期、设置联动、预览刷新、打印提交 |
| PdfPrintWorkspaceWindow | 独立窗口:标题行 + 工作区 + 主题切换(DWM 标题栏跟随) |
| PdfDocumentManager | QPdfDocument 生命周期(密码/空态/失败态) |
| PdfRenderService / PdfThumbnailCache | 缩略图异步渲染 + 代际缓存 |
| PdfPreviewWidget | 文档预览 / 打印预览(按 SheetPlan 合成,双面翻面显示) |
| PdfThumbnailPanel | 页面缩略图面板 |
| PrintSettingsPanel | 卡片式设置组(打印机/范围/份数/纸张/单双面/色彩/缩放/N-up/边距) |
| PrintPresetWidget | 预设(默认/学术论文/双面省纸/单面高清/黑白草稿 + 自定义持久化) |
| PrinterSelector | 打印机卡片:真实枚举 + 状态 + 能力摘要 + 管理设备 |
| PrintTaskPanel | 底部任务面板:真实 spooler 状态(1s EnumJobs 轮询)/ SetJob 取消 |
| PrintLayoutEngine | 纯布局计算:范围解析、页序、SheetPlan(N-up/双面/反向) |
| PrintController | GDI 引擎:DEVMODE 覆盖 → 整页 Qt 合成 → 单次 blit |
| PrintJobManager | 任务生命周期 + Windows 队列真实状态 |
| ThemeManager | 浅色/深色 token + QSS 生成 + QPainter 矢量图标 |

## 打印引擎要点(踩坑记录)

1. **整页合成 + 单次 blit**:每页在 Qt 侧合成白底 + 边距 + N-up 单元,
   再用一次 `StretchDIBits`(RGB32、bottom-up、COLORONCOLOR)送 GDI。
   逐单元 blit 会在 Print to PDF 等驱动的带缓冲上留下黑边/黑页。
2. `StartPage` 会重置拉伸模式为 BLACKONWHITE(AND 运算 → 全黑),每次 blit 前必须显式 `SetStretchBltMode`。
3. pdfium 在无窗口测试进程里 `QPdfDocument::render` 不出图(alpha=0),
   打印自测只断言页数;内容正确性用工作台「保存为 PDF」人工/自动化核对。
4. 手动双面:奇数页升序 → 提示放纸 → 偶数页降序;自动双面走 DEVMODE 由驱动翻面。

## 测试

- `MswritePwsLayoutTests`:25 项布局/范围/SheetPlan 断言
- `MswritePwsPrintTests`:12 项端到端(1-up/2-up/自定义范围 → Microsoft Print to PDF,页数校验)

## 已实现

真实打印机枚举与能力摘要;范围(全部/当前/自定义+奇偶筛选);份数与逐份;
纸张与方向;单双面(含手动双面两遍流);彩色/灰度;实际大小/适应/缩小超大/自定义缩放;
每页 1/2/4/6/9/16 页;边距预设 + 自定义四边距;反向;自动居中/旋转;
文档预览 / 打印预览双模式;任务面板真实队列状态与取消;保存为 PDF;浅色/深色主题。

## 未实现(后续版本)

- 小册子/海报排版、水印、页眉页脚
- 打印任务高级控制(优先级、定时)
- 装订边距按双面内外侧区分
