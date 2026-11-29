@echo off
rem Builds OoTBridgeEquip.dll (the HSML code mod) with MSVC x64.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
cl /nologo /LD /O2 /W3 /MT oot_bridge_equip.c /Fe:OoTBridgeEquip.dll /link /NOLOGO || exit /b 1
echo built %~dp0OoTBridgeEquip.dll
