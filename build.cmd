@echo off
setlocal
set "VSDIR=C:\BuildTools"
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat" set "VSDIR=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools"
if not exist "%~dp0build" mkdir "%~dp0build"
if not exist "%~dp0build\x86" mkdir "%~dp0build\x86"

echo === x64 ===
call "%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul || exit /b 1
if not exist "%~dp0build\app.res" (
    cd /d "%~dp0src" || exit /b 1
    rc /nologo /fo "..\build\app.res" app.rc || exit /b 1
)
cd /d "%~dp0build" || exit /b 1
cl /nologo /W3 /O1 /Gy /GL /MT /DUNICODE /D_UNICODE /EHsc /utf-8 "..\src\main.cpp" "app.res" /link /SUBSYSTEM:WINDOWS /OUT:SFX_Analyzer.exe /LTCG /OPT:REF /OPT:ICF /MANIFEST:EMBED /MANIFESTINPUT:"..\app.manifest" user32.lib gdi32.lib comctl32.lib comdlg32.lib shell32.lib ole32.lib advapi32.lib version.lib wintrust.lib crypt32.lib
if errorlevel 1 exit /b 1

echo === x86 ===
call "%VSDIR%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul || exit /b 1
cd /d "%~dp0build\x86" || exit /b 1
cl /nologo /W3 /O1 /Gy /GL /MT /DUNICODE /D_UNICODE /EHsc /utf-8 "..\..\src\main.cpp" "..\app.res" /link /SUBSYSTEM:WINDOWS /MACHINE:X86 /OUT:SFX_Analyzer.exe /LTCG /OPT:REF /OPT:ICF /MANIFEST:EMBED /MANIFESTINPUT:"..\..\app.manifest" user32.lib gdi32.lib comctl32.lib comdlg32.lib shell32.lib ole32.lib advapi32.lib version.lib wintrust.lib crypt32.lib
if errorlevel 1 exit /b 1

echo BUILT: %~dp0build\SFX_Analyzer.exe (x64)
echo BUILT: %~dp0build\x86\SFX_Analyzer.exe (x86)
