# Builds BntxDump.exe into the Switch Toolbox folder (like run.ps1) and exports every texture of one BNTX to PNG.
# usage: powershell -File bntxdump.ps1 <file.bntx> <out dir> [name regex]
param([Parameter(Mandatory = $true)][string]$Bntx, [Parameter(Mandatory = $true)][string]$Out, [string]$Filter = "")
$ErrorActionPreference = 'Stop'
$base = Resolve-Path "$PSScriptRoot\..\.."
$W = "$base\tools\dl-switchtoolbox\SwitchToolbox"
$src = "$PSScriptRoot\BntxDump.cs"
$exe = "$W\BntxDump.exe"
# probing path for Lib\ (OpenTK and friends), as BfresExport has
if (-not (Test-Path "$exe.config")) { Copy-Item "$W\BfresExport.exe.config" "$exe.config" }
if (-not (Test-Path $exe) -or (Get-Item $src).LastWriteTime -gt (Get-Item $exe).LastWriteTime) {
    $csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
    $refs = "Toolbox.Library.dll", "FirstPlugin.Plg.dll", "Syroot.NintenTools.NSW.Bfres.dll",
            "Syroot.NintenTools.NSW.Bntx.dll", "Gl_EditorFramework.dll" | ForEach-Object { "/r:$W\$_" }
    $libs = Get-ChildItem "$W\Lib" -Filter "OpenTK*.dll" | ForEach-Object { "/r:$($_.FullName)" }
    & $csc /nologo /target:exe /platform:x64 /out:$exe @refs @libs /r:System.Windows.Forms.dll /r:System.Drawing.dll $src
    if ($LASTEXITCODE -ne 0) { throw "compile failed" }
}
$bntxFull = (Resolve-Path $Bntx).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$outFull = (Resolve-Path $Out).Path
Push-Location $W
try {
    if ($Filter) { & $exe $bntxFull $outFull $Filter } else { & $exe $bntxFull $outFull }
} finally { Pop-Location }
