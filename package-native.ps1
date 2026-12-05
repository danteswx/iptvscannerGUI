$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Set-Location $PSScriptRoot
$root = $PSScriptRoot
$log = Get-Content Temp\native-build.log -Raw -Encoding UTF8
if ($log -notmatch '(?m)^Built and tested:' -or $log -notmatch 'native_capture_tests passed' -or $log -notmatch 'Native GUI \(offline\): \d+ assertions passed') { throw 'A complete successful native build is required before packaging.' }
$builtAt = (Get-Item Temp\native-build.log).LastWriteTimeUtc
$inputs = @(Get-ChildItem native,tests,iptvscanner\Include -File -Recurse) + @(Get-Item build-native.cmd,iptvscanner\media_packet.h)
if ($inputs | Where-Object { $_.LastWriteTimeUtc -gt $builtAt }) { throw 'Native source/tests changed after the successful build. Rebuild before packaging.' }
foreach ($name in @('avformat','avcodec','swscale','avutil')) {
    if (!(Test-Path "Temp\ffmpeg-min\lib\lib$name.a")) { throw "Missing FFmpeg library: $name" }
}
$stage = Join-Path $root 'Temp\release\iptvscannerGUI-windows-x64'
if (Test-Path $stage) { Remove-Item -LiteralPath $stage -Recurse -Force }
$dirs = @('', 'relink\obj', 'relink\lib', 'relink\config', 'licenses', 'sources', 'source\native', 'source\tests', 'source\iptvscanner', 'verification')
foreach ($d in $dirs) { New-Item -ItemType Directory -Force (Join-Path $stage $d) | Out-Null }
Copy-Item build\native\iptvscannerGUI.exe $stage
$docs = @('README.md','ORIGIN.zh-CN.md','CHANGELOG.md','NATIVE.zh-CN.md','BUILD-NATIVE.zh-CN.md','THIRD-PARTY.zh-CN.md','NATIVE-VERIFICATION.zh-CN.md')
foreach ($f in $docs) { Copy-Item $f $stage; Copy-Item $f (Join-Path $stage 'source') }
Copy-Item relink-native.cmd $stage
foreach ($name in @('core','engine','media_probe','media_capture','main')) { Copy-Item "build\native\obj\$name.obj" (Join-Path $stage 'relink\obj') }
Copy-Item build\native\obj\app.res (Join-Path $stage 'relink\obj')
Copy-Item Temp\ffmpeg-min\lib\*.a (Join-Path $stage 'relink\lib')
Copy-Item native\app.manifest (Join-Path $stage 'relink')
Copy-Item Temp\ffmpeg-min\config.h,Temp\ffmpeg-min\config_components.h,Temp\ffmpeg-min\config.mak (Join-Path $stage 'relink\config')
Copy-Item native\build-ffmpeg.sh (Join-Path $stage 'relink\config')
Copy-Item Temp\deps\ffmpeg-7.1.6\COPYING.LGPLv2.1 (Join-Path $stage 'licenses\FFmpeg-COPYING.LGPLv2.1')
Copy-Item Temp\deps\ffmpeg-7.1.6\LICENSE.md (Join-Path $stage 'licenses\FFmpeg-LICENSE.md')
Copy-Item iptvscanner\Include (Join-Path $stage 'licenses\pcap-headers') -Recurse
$ffmpegSource = 'Temp\deps\ffmpeg-7.1.6.tar.xz'
if ((Get-FileHash $ffmpegSource -Algorithm SHA256).Hash -ne 'D1406DEA139DBA8B99409D78222272FE25FE30CC5DAD7E11C70874F45E4ED17F') { throw 'FFmpeg source hash mismatch.' }
Copy-Item $ffmpegSource (Join-Path $stage 'sources')
foreach ($signature in @('ffmpeg-7.1.6.tar.xz.asc','ffmpeg-devel.asc')) {
    $path = Join-Path 'Temp\deps' $signature
    if (Test-Path $path) { Copy-Item $path (Join-Path $stage 'sources') }
}
Copy-Item native\* (Join-Path $stage 'source\native')
Copy-Item tests\*.cpp,tests\*.inl (Join-Path $stage 'source\tests')
if (Test-Path tests\fixtures) { Copy-Item tests\fixtures (Join-Path $stage 'source\tests') -Recurse }
Copy-Item iptvscanner\media_packet.h (Join-Path $stage 'source\iptvscanner')
Copy-Item iptvscanner\Include (Join-Path $stage 'source\iptvscanner\Include') -Recurse
Copy-Item build-native.cmd,build-ffmpeg.cmd,prepare-native-deps.ps1,relink-native.cmd,package-native.ps1 (Join-Path $stage 'source')
Copy-Item .gitignore (Join-Path $stage 'source')
Copy-Item licenses (Join-Path $stage 'source\licenses') -Recurse
Copy-Item gui-preview (Join-Path $stage 'source\gui-preview') -Recurse
Copy-Item Temp\native-build.log (Join-Path $stage 'verification\native-build.log')
Copy-Item Temp\ffmpeg-features-build.log (Join-Path $stage 'verification\ffmpeg-build.log')
# Only publication copies are normalized; raw local records remain untouched.
$configText = Get-Content 'Temp\ffmpeg-min\config.mak' -Raw -Encoding UTF8
$roots = @($root, $root.Replace('\','/'))
if ($configText -match '(?m)^prefix=(.+)/Temp/ffmpeg-min\s*$') {
    $cachedRoot = $Matches[1].Trim()
    $roots += $cachedRoot
    $roots += $cachedRoot.TrimStart('/')
    $roots += $cachedRoot.Replace('/','\')
    if ($cachedRoot -match '^/([a-zA-Z])/(.+)$') {
        $windowsRoot = $Matches[1] + ':\' + $Matches[2].Replace('/','\')
        $roots += $windowsRoot
        $roots += $windowsRoot.Replace('\','/')
    }
}
$records = @('verification\native-build.log','verification\ffmpeg-build.log','relink\config\config.h','relink\config\config_components.h','relink\config\config.mak')
foreach ($record in $records) {
    $path = Join-Path $stage $record
    $text = Get-Content $path -Raw -Encoding UTF8
    foreach ($privateRoot in ($roots | Select-Object -Unique | Sort-Object { $_.Length } -Descending)) {
        $text = [regex]::Replace($text, [regex]::Escape($privateRoot), 'SOURCE_ROOT', [Text.RegularExpressions.RegexOptions]::IgnoreCase)
    }
    [IO.File]::WriteAllText($path, $text, [Text.UTF8Encoding]::new($false))
}
$files = Get-ChildItem $stage -File -Recurse | Sort-Object FullName
$checksums = foreach ($file in $files) {
    $relative = $file.FullName.Substring($stage.Length + 1).Replace('\','/')
    '{0}  {1}' -f (Get-FileHash $file.FullName -Algorithm SHA256).Hash, $relative
}
[IO.File]::WriteAllLines((Join-Path $stage 'SHA256SUMS.txt'), $checksums, [Text.UTF8Encoding]::new($false))
$nextZip = Join-Path $root 'Temp\release\iptvscannerGUI-windows-x64.next.zip'
Compress-Archive -Path $stage -DestinationPath $nextZip -CompressionLevel Optimal -Force
Write-Output "Candidate package: $nextZip"
Get-Item $nextZip | Select-Object FullName,Length
Get-FileHash $nextZip -Algorithm SHA256
