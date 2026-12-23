# iptvscannerGUI

**原生 Windows IPTV 组播扫描器**：扫描、频道详情、勾选导出、手动改名和单频道画面预览，一套 Win32 界面完成。

Windows 10/11 x64 · C++17 / Win32 · Npcap · 静态精简 FFmpeg 7.1.6

> 不是浏览器壳，不调用或释放 `ffmpeg.exe` / `ffprobe.exe`；不是 IPTV 播放器，也不附带频道源或 Npcap 驱动。

## 界面截图

[![IPTV Scanner 原生 Windows 界面：扫描设置、频道列表、频道详情与单频道画面预览](docs/images/gui-screenshot.jpg)](docs/images/gui-screenshot.jpg)

点击图片可查看原尺寸。截图中的频道与网络参数仅作界面展示，不代表软件附带频道源。

## 下载与快速开始

1. 从 [Releases](https://github.com/danteswx/iptvscannerGUI/releases) 下载 `iptvscannerGUI-windows-x64.zip`，解压**完整软件包**。GitHub 自动生成的 Source code ZIP 是源码，不是可直接运行的成品。
2. 从 [Npcap 官网](https://npcap.com/) 安装驱动，建议选择 **WinPcap API-compatible Mode**。若驱动配置为仅管理员使用，请以管理员身份运行。
3. 启动 `iptvscannerGUI.exe`，选实际连接 IPTV 的 IPv4 网卡，先扫描少量已知频道。
4. 勾选频道，按需补全详情或修改名称，再保存 M3U。单击一行使其高亮后，点“获取截图”可手动取一帧。

换版前请先导出旧程序中的 M3U，并把新包解压到独立目录。软件未签名，Windows 可能提示未知发布者；请核对 Release 的 SHA-256，不建议关闭系统安全保护。

目前 GitHub Release 的运行包仍为 v1.0.0。下文的 `--mcp` 功能适用于 v1.1.0 源码构建。

## 功能

- **真实组播发现**：校验 UDP/TS、RTP/TS；同一地址、端口、封装至少 3 个有效报文，不按固定端口过滤。
- **独立详情队列**：频道名、服务商、节目号、视频编码、分辨率、帧率、接收码率估算、音频编码/采样率/声道。扫描结束不代表详情队列完成。
- **即时分辨率多选**：576 / 720 / 1080 / 2160 按高度并集勾选，不隐藏行、无应用按钮，兼容晚到详情及手动选择。
- **手动改名**：双击名称、F2 或按钮编辑；不会被晚到的媒体名称覆盖。
- **单频道手动取帧**：原网卡、原地址、原传输类型重新取样；内存上限 960×540，Lanczos 缩放，显示最大 480×270；失败/取消保留旧图。
- **UTF-8 M3U 导出**：支持原始 `rtp://` / `udp://` 或 udpxy 风格 HTTP 前缀，全文预览、覆盖确认与同目录原子保存。
- **原生交互**：七列列表、RichEdit 长详情与 M3U 全文选择/滚动、独立扫描计时、高 DPI 与必要的窄窗滚动。

## 本地 MCP（v1.1.0）

把 [配置示例](mcp-config.example.json) 的 `command` 改为新版 `iptvscannerGUI.exe` 的绝对路径，让客户端以 `--mcp` 参数启动。MCP 通过本地 stdio 打开独立可见窗口，不监听端口、不接管已有窗口；普通双击不会启用服务。

客户端可以配置扫描、读取频道、按分辨率勾选和获取单频道 PNG。改名需显式确认并匹配当前名称；图片识别由客户端完成，M3U 仍从 GUI 保存。完整工具说明见 [使用手册](NATIVE.zh-CN.md#本地-mcp)。

## 默认参数

| 项目 | 默认值 |
| --- | --- |
| 地址范围 | `239.49.0.0`–`239.49.0.255` |
| 端口 | 留空自动发现 |
| 每地址观察 | 3000 ms |
| 扫描线程 | 4（可选 1–32） |
| 详情探测 | 开启，并发 2（1–4），超时 8 秒（1–30） |
| 输出目录 | `./`，相对 **EXE 所在目录** |
| 文件名 | `IPTV-YYYY-MM-DD_HH-MM-SS.m3u` |
| HTTP 前缀 | `http://192.168.10.1:5140`；清空则导出原始组播地址 |

默认地址/前缀只是可修改设置，不表示附带服务器或可用频道。详细行为见 [使用手册](NATIVE.zh-CN.md)。

## 软件基础来源与 AI 制作说明

本项目基于 [sdhzdmzzl/iptv_channel_scanner_windows](https://github.com/sdhzdmzzl/iptv_channel_scanner_windows) 的 Windows 组播扫描思路及其 [danteswx Fork](https://github.com/danteswx/iptv_channel_scanner_windows) 修复工作发展而来；基线提交为 `3dceeeaa02f09b1be87ed8da4c3582056403a553`。

它不是给旧 CLI 加网页外壳：GUI 使用独立 Win32/C++17 入口与扫描/详情/取帧调度，复用修复后的报文校验和 pcap 头文件。原 CLI 在原仓库独立维护。

**由 PI-Desktop AI 编程助手协助制作，danteswx 提出需求并审阅。** AI 辅助完成原生界面、功能实现、测试和发布资料，不将上游代码、FFmpeg 或 Npcap 归为 AI 原创；不虚构具体模型版本。详见 [来源与贡献说明](ORIGIN.zh-CN.md)。

## 源码与构建

- `native/`：原生界面、模型、扫描引擎、详情分析与内存取帧。
- `iptvscanner/media_packet.h`、`iptvscanner/Include/`：共享报文解析和 pcap 编译头文件，**不是旧 CLI 主程序**。
- `tests/`：报文、核心、媒体、MPEG-2 真实离线解码、引擎替身、真实 HWND 回归。
- `gui-preview/revision-03/`：历史 HTML 交互设计参考，全为离线模拟，不是生产程序。

构建环境及命令见 [构建与 LGPL 重链接](BUILD-NATIVE.zh-CN.md)。成品 ZIP 提供精确 FFmpeg 源码、许可、静态库、应用对象与重链接脚本；不要为了缩小成品而删掉这些合规资料。

## 验证与限制

[验证记录](NATIVE-VERIFICATION.zh-CN.md) 区分离线测试、包校验、重链接、目视边界与未做的现场验收。

仅支持 IPv4 / Ethernet 抓包，不做 IP 分片重组。详情/画面受加密、关键帧、表周期、丢包和编码影响；截图只有单帧，不保证长期流畅播放。MPEG-2 已有真实离线画面测试；H.264/HEVC/MPEG-4 虽已编入，尚未以真实相应样本逐一验收。没有自动/批量截图、连续播放、OCR 或截图文件保存。

请仅在有权使用的网络中运行；本项目不提供账号、付费频道解锁或网络权限绕过。

## 许可与致谢

FFmpeg 以 **LGPL 2.1-or-later** 配置构建，保留用户替换库、重链接和调试修改版库的权利。Npcap 独立安装、独立许可。

原始扫描器未附顶层开源许可证，本项目不擅自把全部上游内容重新标记为 MIT/GPL。保留文件内原有声明；再分发前请确认上游授权。组件来源及具体条款见 [第三方说明](THIRD-PARTY.zh-CN.md)。

**This product includes software developed by the Computer Systems Engineering Group at Lawrence Berkeley Laboratory.**
