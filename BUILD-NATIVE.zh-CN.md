# 构建与 LGPL 重新链接

## 环境

- Windows x64；Visual Studio 2019/2022 或 Build Tools，C++ x64 工具与 Windows SDK。
- Git for Windows（包含 Bash/Perl/AWK）；Python 3.12+（`tarfile` 安全解压过滤）。
- FFmpeg 7.1.6；项目本地 GNU Make 4.4.1。应用使用 MSVC `/MT`。
- Npcap 只在实际扫描时需要；离线构建与测试无需驱动。

## 从干净源码树构建

在仓库根目录运行 PowerShell：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\prepare-native-deps.ps1
if ($LASTEXITCODE -ne 0) { throw 'Dependency preparation failed' }

# 自动从 PATH 中的 Git for Windows 定位 Bash；找不到时设置为实际安装位置。
# $env:GIT_BASH = 'C:\Program Files\Git\bin\bash.exe'
cmd /c '.\build-ffmpeg.cmd > Temp\ffmpeg-features-build.log 2>&1'
if ($LASTEXITCODE -ne 0) { throw 'FFmpeg build failed' }
cmd /c '.\build-native.cmd > Temp\native-build.log 2>&1'
if ($LASTEXITCODE -ne 0) { throw 'Native build/test failed' }
```

初次准备需要联网，脚本校验固定的 FFmpeg/Make SHA-256；Python 包与缓存只安装到 `Temp/deps`，不修改全局 Python 环境。不需要 GitHub Token。

可把发行包的 `sources/ffmpeg-7.1.6.tar.xz` 预先复制到 `Temp/deps`，避免重复下载。官方签名/公钥是附加来源材料；准备脚本使用 SHA-256 核对，不宣称自动完成 GPG 身份认证。

输出为 `build/native/iptvscannerGUI.exe`；FFmpeg 头文件、四个静态库及配置在 `Temp/ffmpeg-min`。测试及中间文件在 `build`/`Temp`，不应提交到 Git。

`build-native.cmd` 依次运行报文、核心、媒体详情、真实离线 MPEG-2 解码、替身引擎、真实 HWND GUI 以及生产 EXE `--ui-smoke`。后者只打开空窗口后退出，不扫描组播。GUI 回归可能短暂创建测试窗口；不要与正在扫描的生产实例混淆。

## 生成候选软件包

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\package-native.ps1
if ($LASTEXITCODE -ne 0) { throw 'Packaging failed' }
```

输出 `Temp/release/iptvscannerGUI-windows-x64.next.zip`，不会创建 GitHub Release。打包要求完整成功日志与未变更的生产输入；包含 README/使用/构建/来源/第三方/验证说明、应用源码、FFmpeg 精确源码、许可、四个静态库、五个应用对象和 `app.res`。

公开日志与 FFmpeg 配置中的当前构建根路径会替换为 `SOURCE_ROOT`，只用于来源记录，不作为可直接复用的配置脚本。重建使用 `native/build-ffmpeg.sh`；本地原始日志不变。

发布前必须校验包内 `SHA256SUMS.txt`，实际解压并运行重链接和双 EXE 冒烟；不应只检查打包暂存目录。

## 重新链接或替换 LGPL 库

在**完整软件包解压根目录**（不是 Git 仓库根目录）运行：

```powershell
cmd /c .\relink-native.cmd
if ($LASTEXITCODE -ne 0) { throw 'Relink failed' }
.\iptvscannerGUI-relinked.exe --ui-smoke
```

软件包提供 `relink/obj`、`relink/lib`、`relink/app.manifest`。输出 `iptvscannerGUI-relinked.exe`，不覆盖原版。

替换库时，按 x64/MSVC、静态 CRT、FFmpeg 7.1 ABI 及所需组件构建修改后的 FFmpeg，再设置 `$env:FFMPEG_LIB_DIR` 为自己的库目录。应用不校验替换库的哈希，不阻止修改/调试 LGPL 库；ABI/头文件变化时需重新编译应用源码。允许为调试修改版 LGPL 库进行必要的逆向工程。

## 构建边界

仅静态 avformat/avcodec/swscale/avutil；禁用 GPL/nonfree/version3、外部程序、网络协议、编码器、复用器。pcap 在运行时从可信系统目录加载；无需复制 Npcap DLL。资源、图标生成脚本、测试 fixture 均在源码中。

`gui-preview/revision-03` 只是历史设计参考，不参与构建。真实媒体 fixture 在内存生成，未附带现场频道抓包。
