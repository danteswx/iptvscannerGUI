# 第三方组件、来源与许可

## FFmpeg 7.1.6

- https://ffmpeg.org/ ，版权归 FFmpeg 开发者及各文件原作者。
- 源码：https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz
- SHA-256：`D1406DEA139DBA8B99409D78222272FE25FE30CC5DAD7E11C70874F45E4ED17F`
- 制作阶段曾用官方 detached signature 校验通过；签名 key fingerprint：`FCF986EA15E6E293A5644F10B4322F04D67658D8`。公钥来自 FFmpeg 网站，本地信任链未认证，不能将“签名一致”描述为独立身份背书。首次公开整理沿用该精确源码，并重新核对 SHA-256，不声称重新执行了 GPG 验证。
- 编译为 **LGPL 2.1-or-later**；配置 `CONFIG_GPL=0`、`CONFIG_NONFREE=0`、`CONFIG_VERSION3=0`。未修改 FFmpeg 源码。
- 静态链接 libavformat 61.7.103、libavcodec 61.19.101、libswscale 8.3.100、libavutil 59.39.100。swscale 用于手动帧的内存转换/缩放；编码器、复用器、网络协议及命令行工具仍禁用。具体配置及组件宏见软件包 `relink/config`。
- 包内 `licenses/FFmpeg-COPYING.LGPLv2.1` / `FFmpeg-LICENSE.md` 保留许可全文与说明，`sources/ffmpeg-7.1.6.tar.xz` 为精确对应源码，`relink/obj` 为本应用可重新链接对象文件，`relink/lib` 为本次静态库。操作见 `BUILD-NATIVE.zh-CN.md`。
- 允许用户修改 LGPL 库并重新链接，以及为调试该修改而进行必要的逆向工程。不得在后续分发许可中禁止这些行为。库及软件均不提供适销性或特定用途保证。

## Npcap / pcap API

- 运行时通过可信 Windows 系统目录动态加载 Npcap，未把 DLL/驱动放入本软件包。下载与许可：https://npcap.com/ 。Npcap 的许可与此应用/FFmpeg 分开，批量或商业再分发须另行核对其条款。
- 编译使用原仓库 `iptvscanner/Include` 中的 pcap 头文件，其原始版权与许可保留在源码与 `licenses/pcap-headers` 中。
- 必要致谢：**This product includes software developed by the Computer Systems Engineering Group at Lawrence Berkeley Laboratory.**

## 构建工具（不作为应用运行组件分发）

- Microsoft Visual C++ / Windows SDK：微软许可；本应用使用 Microsoft 静态运行库。
- Git for Windows / MSYS2 Make 4.4.1：相应项目许可，Make 本身 GPLv3+，只是构建工具，不会使被构建的本应用/FFmpeg 自动改为 GPL。
- Make 下载：`https://repo.msys2.org/msys/x86_64/make-4.4.1-2-x86_64.pkg.tar.zst`；SHA-256 `2408AF61717DAE87B00C855B132769A125C708907FC94A46BB16DAE076113E5C`。
- Python 与项目内 zstandard 0.25.0 只用于安全解压和构建准备，不随运行包执行。

## 上游工程授权说明

原始项目 `https://github.com/sdhzdmzzl/iptv_channel_scanner_windows` 及维护 Fork `https://github.com/danteswx/iptv_channel_scanner_windows`（基线 `3dceeeaa02f09b1be87ed8da4c3582056403a553`）均未附顶层 LICENSE。不得据此宣称整个工程已是 MIT/GPL 等开源许可。保留文件中的原有声明；公开/商业再分发前需确认上游授权。本次新增原生功能、测试和脚本提供源码及对象文件；来源和 AI 分工见 `ORIGIN.zh-CN.md`。此说明不缩减 FFmpeg LGPL 赋予的权利。
