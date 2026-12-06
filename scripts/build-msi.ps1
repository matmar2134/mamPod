# Builds the mamPod Windows installer (.msi) from dist/mamPod.
#
# Run scripts/deploy-windows.sh first. Needs the WiX Toolset 5 command-line
# tool:  dotnet tool install --global wix --version 5.0.2
#
#   ./scripts/build-msi.ps1 -Version 0.1.0 [-Output mamPod-0.1.0-windows-x64.msi]
param(
    [Parameter(Mandatory = $true)][string]$Version,
    [string]$DistDir = "dist/mamPod",
    [string]$Output = "mamPod-$Version-windows-x64.msi",
    [string]$Wix = "wix"
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    if (-not (Test-Path "$DistDir/mamPod.exe")) {
        throw "$DistDir/mamPod.exe not found. Run scripts/deploy-windows.sh first."
    }
    foreach ($ext in "WixToolset.UI.wixext/5.0.2", "WixToolset.Util.wixext/5.0.2") {
        & $Wix extension add --global $ext
        if ($LASTEXITCODE -ne 0) { throw "wix extension add $ext failed" }
    }
    $dist = (Resolve-Path $DistDir).Path
    & $Wix build installer/mamPod.wxs `
        -arch x64 `
        -ext WixToolset.UI.wixext -ext WixToolset.Util.wixext `
        -d "Version=$Version" -d "DistDir=$dist" -d "LicenseRtf=installer/license.rtf" -d "IconFile=resources/icons/mamPod.ico" -d "DialogBmp=installer/dialog.bmp" -d "BannerBmp=installer/banner.bmp" `
        -o $Output
    if ($LASTEXITCODE -ne 0) { throw "wix build failed with exit code $LASTEXITCODE" }
    Remove-Item ([IO.Path]::ChangeExtension($Output, ".wixpdb")) -ErrorAction SilentlyContinue
    Get-Item $Output | Format-List Name, Length
} finally {
    Pop-Location
}
