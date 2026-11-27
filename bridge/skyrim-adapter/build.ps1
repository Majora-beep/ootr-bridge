# Configure + build the Skyrim adapter with Visual Studio 18's bundled CMake and vcpkg.
$ErrorActionPreference = 'Stop'
$vs = 'C:\Program Files\Microsoft Visual Studio\18\Community'
$env:VCPKG_ROOT = "$vs\VC\vcpkg"
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
Set-Location $PSScriptRoot
& $cmake --preset default; if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $cmake --build --preset default; exit $LASTEXITCODE
