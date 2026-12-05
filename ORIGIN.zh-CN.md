# 基础来源与制作说明

## 来源链

1. 原始项目：[sdhzdmzzl/iptv_channel_scanner_windows](https://github.com/sdhzdmzzl/iptv_channel_scanner_windows)。提供 Windows 命令行组播扫描的基础工程。
2. 维护 Fork：[danteswx/iptv_channel_scanner_windows](https://github.com/danteswx/iptv_channel_scanner_windows)。本地修复基于 `3dceeeaa02f09b1be87ed8da4c3582056403a553`，主要解决无媒体结构校验导致的端口误报，并完善网卡使用和构建回归。
3. 本项目：[danteswx/iptvscannerGUI](https://github.com/danteswx/iptvscannerGUI)。在这项基础工作上形成独立原生 Win32/C++17 应用，继续使用修复后的共享报文解析器和原 pcap 头文件；没有包含旧 CLI 的 `main` 或旧 EXE。

原生界面、频道模型、独立发现/详情队列、手动取帧、UTF-8 M3U 保存及测试属于本次扩展工作。FFmpeg、pcap/Npcap、Windows 系统组件的权利归各自作者；项目不声称所有代码从零原创。

## 人与 AI 的分工

**由 PI-Desktop AI 编程助手协助制作，danteswx 提出需求并审阅。**

- danteswx：提出目标、运行环境和交互要求，反馈问题，审阅设计与交付内容。
- PI-Desktop AI 编程助手：协助源码分析、原生界面与功能实现、测试、构建验证和发布文档整理。
- 不指定无法可靠核实的具体 AI 模型，也不以 AI 名义保证代码无缺陷、现场频道可用或拥有上游再许可权。

## 设计资料的地位

`gui-preview/revision-03` 是保留的离线历史设计参考。里面的频道、按钮状态和画面均为模拟，HTML/CSS 不是生产程序运行依赖。原生实现以后续用户确认与实际源码为准，例如当前显示上限 480×270、内存帧上限 960×540，不能拿旧预览的 288×162 当作当前规格。

## 授权边界

原扫描器与维护 Fork 在核对时均无顶层 LICENSE。因此没有给整个派生工程添加 MIT/GPL 等统一许可证；保留源文件已有版权/许可，发布者仍需确认上游再分发授权。FFmpeg 的 LGPL 权利不因该说明缩减。具体组件材料见 [THIRD-PARTY.zh-CN.md](THIRD-PARTY.zh-CN.md)。
