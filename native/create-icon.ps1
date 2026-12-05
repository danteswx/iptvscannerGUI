# Original radar/scan icon. No external images, fonts, modules or network required.
# Regenerate: powershell -NoProfile -ExecutionPolicy Bypass -File native\create-icon.ps1
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$sizes = @(16, 24, 32, 48, 64, 128, 256)
$images = @()
foreach ($size in $sizes) {
    $bitmap = New-Object System.Drawing.Bitmap ($size * 4), ($size * 4)
    $g = [System.Drawing.Graphics]::FromImage($bitmap)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.ScaleTransform(($size * 4 / 256.0), ($size * 4 / 256.0))
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    foreach ($arc in @(@(8,8,0), @(184,8,90), @(184,184,180), @(8,184,270))) {
        # Clockwise rounded square: upper-left, upper-right, lower-right, lower-left.
        $start = (180 + $arc[2]) % 360
        $path.AddArc([single]$arc[0], [single]$arc[1], 64, 64, [single]$start, 90)
    }
    $path.CloseFigure()
    $background = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(30, 83, 177))
    $g.FillPath($background, $path)
    $ring = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(100, 200, 247)), 7
    $g.DrawEllipse($ring, 42, 42, 172, 172)
    $g.DrawEllipse($ring, 82, 82, 92, 92)
    $sector = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(85, 87, 235, 213))
    $g.FillPie($sector, 42, 42, 172, 172, 290, 30)
    $sweep = New-Object System.Drawing.Pen ([System.Drawing.Color]::White), 11
    $sweep.StartCap = $sweep.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $g.DrawLine($sweep, 128, 128, 194, 73)
    $dot = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(118, 255, 212))
    $g.FillEllipse($dot, 69, 147, 20, 20)
    $g.FillEllipse([System.Drawing.Brushes]::White, 119, 119, 18, 18)
    $small = New-Object System.Drawing.Bitmap $size, $size
    $sg = [System.Drawing.Graphics]::FromImage($small)
    $sg.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $sg.DrawImage($bitmap, 0, 0, $size, $size)
    $stream = New-Object System.IO.MemoryStream
    $small.Save($stream, [System.Drawing.Imaging.ImageFormat]::Png)
    $images += ,$stream.ToArray()
    $stream.Dispose(); $sg.Dispose(); $small.Dispose()
    $dot.Dispose(); $sweep.Dispose(); $sector.Dispose(); $ring.Dispose()
    $background.Dispose(); $path.Dispose(); $g.Dispose(); $bitmap.Dispose()
}
$destination = Join-Path $PSScriptRoot 'app.ico'
$file = [System.IO.File]::Create($destination)
$writer = New-Object System.IO.BinaryWriter $file
try {
    $writer.Write([uint16]0); $writer.Write([uint16]1); $writer.Write([uint16]$sizes.Count)
    $offset = 6 + 16 * $sizes.Count
    for ($i = 0; $i -lt $sizes.Count; $i++) {
        $dimension = $sizes[$i] % 256
        $writer.Write([byte]$dimension); $writer.Write([byte]$dimension)
        $writer.Write([byte]0); $writer.Write([byte]0)
        $writer.Write([uint16]1); $writer.Write([uint16]32)
        $writer.Write([uint32]$images[$i].Length); $writer.Write([uint32]$offset)
        $offset += $images[$i].Length
    }
    foreach ($image in $images) { $writer.Write([byte[]]$image) }
} finally { $writer.Dispose(); $file.Dispose() }
Write-Host "Created $destination ($($sizes -join ', ') px)"
