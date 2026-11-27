# Builds BfresExport.exe into the Switch Toolbox folder and runs it.
# usage: powershell -File run.ps1 <model paths relative to extracted\> ...
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$Models)
$ErrorActionPreference = 'Stop'
$base = Resolve-Path "$PSScriptRoot\..\.."
$W = "$base\tools\dl-switchtoolbox\SwitchToolbox"
$src = "$PSScriptRoot\BfresExport.cs"
$exe = "$W\BfresExport.exe"
if (-not (Test-Path $exe) -or (Get-Item $src).LastWriteTime -gt (Get-Item $exe).LastWriteTime) {
    $csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
    $refs = "Toolbox.Library.dll", "FirstPlugin.Plg.dll", "Syroot.NintenTools.NSW.Bfres.dll",
            "Syroot.NintenTools.NSW.Bntx.dll", "Gl_EditorFramework.dll" | ForEach-Object { "/r:$W\$_" }
    $libs = Get-ChildItem "$W\Lib" -Filter "OpenTK*.dll" | ForEach-Object { "/r:$($_.FullName)" }
    & $csc /nologo /target:exe /platform:x64 /out:$exe @refs @libs /r:System.Windows.Forms.dll /r:System.Drawing.dll $src
    if ($LASTEXITCODE -ne 0) { throw "compile failed" }
}
$root = "$base\extracted"
$out = "$base\exported"
New-Item -ItemType Directory -Force $out | Out-Null
$argList = @("`"$root`"", "`"$out`"") + ($Models | ForEach-Object { "`"$_`"" })
Push-Location $W
try {
    $p = Start-Process -FilePath $exe -ArgumentList $argList -NoNewWindow -Wait -PassThru `
        -RedirectStandardOutput "$out\log.txt" -RedirectStandardError "$out\err.txt"
} finally { Pop-Location }
"exit $($p.ExitCode)"
Get-Content "$out\log.txt" -Tail 40
Get-Content "$out\err.txt" -Tail 20
