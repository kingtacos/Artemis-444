<#
.SYNOPSIS
    Installs or restores the Artemis-444 True 10-bit 4:4:4 Linear-Light RGB
    DirectX pixel shaders for Sunshine on Windows.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\toggle_444.ps1 -Mode on
    powershell -ExecutionPolicy Bypass -File .\toggle_444.ps1 -Mode off
#>
param(
    [ValidateSet("on", "off")]
    [string]$Mode = "on",

    [string]$SunshineDir = "C:\Program Files\Sunshine"
)

$ErrorActionPreference = "Stop"

$shaderDir = Join-Path $SunshineDir "assets\shaders\directx"
$srcDir    = Join-Path $PSScriptRoot "shaders"

$yDst  = Join-Path $shaderDir "convert_yuv420_planar_y_ps.hlsl"
$uvDst = Join-Path $shaderDir "convert_yuv420_packed_uv_type0_ps.hlsl"

$ySrc  = Join-Path $srcDir "convert_yuv420_planar_y_ps.hlsl"
$uvSrc = Join-Path $srcDir "convert_yuv420_packed_uv_type0_ps.hlsl"

if (-not (Test-Path $yDst) -or -not (Test-Path $uvDst)) {
    throw "Could not find Sunshine DirectX shaders under '$shaderDir'. Pass -SunshineDir if installed elsewhere."
}

# Create one-time backups of the original stock Sunshine shaders.
if (-not (Test-Path "$yDst.stock.bak"))  { Copy-Item $yDst  "$yDst.stock.bak"  -Force }
if (-not (Test-Path "$uvDst.stock.bak")) { Copy-Item $uvDst "$uvDst.stock.bak" -Force }

if ($Mode -eq "on") {
    Copy-Item $ySrc  $yDst  -Force
    Copy-Item $uvSrc $uvDst -Force
    Write-Output "Installed Artemis-444 True 10-bit 4:4:4 RGB shaders into '$shaderDir'."
} else {
    Copy-Item "$yDst.stock.bak"  $yDst  -Force
    Copy-Item "$uvDst.stock.bak" $uvDst -Force
    Write-Output "Restored stock Sunshine DirectX shaders in '$shaderDir'."
}

$svc = Get-Service -Name SunshineService -ErrorAction SilentlyContinue
if ($svc) {
    Restart-Service -Name SunshineService -Force
    Start-Sleep -Seconds 3
    Write-Output ("SunshineService status: " + (Get-Service SunshineService).Status)
} else {
    Write-Output "SunshineService not found; please restart Sunshine manually."
}
