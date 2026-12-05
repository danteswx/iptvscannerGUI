$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
Set-Location $PSScriptRoot
$base = Join-Path $PSScriptRoot 'Temp\deps'
New-Item -ItemType Directory -Force $base, (Join-Path $PSScriptRoot 'Temp\tool-tmp') | Out-Null
$env:TEMP = Join-Path $PSScriptRoot 'Temp\tool-tmp'; $env:TMP = $env:TEMP
$env:PYTHONDONTWRITEBYTECODE = '1'
function Get-Verified($Url, $Name, $Hash) {
    $path = Join-Path $base $Name
    if (-not (Test-Path $path)) { Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile $path }
    if ((Get-FileHash $path -Algorithm SHA256).Hash -ne $Hash) { throw "SHA-256 mismatch: $Name. Remove the invalid archive and retry." }
}
Get-Verified 'https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz' 'ffmpeg-7.1.6.tar.xz' 'D1406DEA139DBA8B99409D78222272FE25FE30CC5DAD7E11C70874F45E4ED17F'
Get-Verified 'https://repo.msys2.org/msys/x86_64/make-4.4.1-2-x86_64.pkg.tar.zst' 'make-4.4.1-2-x86_64.pkg.tar.zst' '2408AF61717DAE87B00C855B132769A125C708907FC94A46BB16DAE076113E5C'
python -m pip install --disable-pip-version-check --target (Join-Path $base 'python') --cache-dir (Join-Path $base 'pip-cache') zstandard==0.25.0
if ($LASTEXITCODE -ne 0) { throw 'Project-local zstandard installation failed.' }
$env:PYTHONPATH = Join-Path $base 'python'
@'
import pathlib, tarfile, zstandard
p = pathlib.Path('Temp/deps')
if not (p/'ffmpeg-7.1.6'/'configure').exists():
    with tarfile.open(p/'ffmpeg-7.1.6.tar.xz') as a: a.extractall(p, filter='data')
if not (p/'make'/'usr'/'bin'/'make.exe').exists():
    with (p/'make-4.4.1-2-x86_64.pkg.tar.zst').open('rb') as src:
        with zstandard.ZstdDecompressor().stream_reader(src) as raw:
            with tarfile.open(fileobj=raw, mode='r|') as a: a.extractall(p/'make', filter='data')
print('Verified archives and extracted local dependencies.')
'@ | python
if ($LASTEXITCODE -ne 0) { throw 'Archive extraction failed.' }
