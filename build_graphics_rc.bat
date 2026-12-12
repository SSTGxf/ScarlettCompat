@echo off
setlocal
set "ROOT=%~dp0"
if not defined VCToolsInstallDir (
  if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" (
    call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64
  ) else if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" (
    call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvarsall.bat" x64
  ) else (
    echo Open an x64 Visual Studio developer command prompt.
    exit /b 1
  )
  if errorlevel 1 exit /b 1
)
set "OUT=%ROOT%out\graphics_rc"
if not exist "%OUT%" mkdir "%OUT%"
pushd "%OUT%" || exit /b 1
cl /nologo /EHsc /std:c++17 /MD /O2 /W4 /I"%ROOT%include" ^
 "%ROOT%tests\shader\sc_lift_compute_main.cpp" ^
 "%ROOT%src\shader\sc_scalar_lift.cpp" ^
 "%ROOT%src\shader\sc_host_compute.cpp" ^
 "%ROOT%src\shader\sc_isa.cpp" ^
 "%ROOT%src\shader\sc_dxil_backend.cpp" ^
 "%ROOT%src\shader\sc_dxil_emit.cpp" ^
 "%ROOT%src\shader\sc_container.cpp" ^
 "%ROOT%src\shader\sc_sha256.cpp" ^
 /Fe:sc_lift_compute.exe /link d3d12.lib
if errorlevel 1 (popd & exit /b 1)
powershell -NoProfile -Command "$p=Start-Process -FilePath '.\sc_lift_compute.exe' -NoNewWindow -PassThru; if(-not $p.WaitForExit(120000)){ taskkill /PID $p.Id /T /F; Write-Error 'Graphics RC watchdog timeout'; exit 1 }; exit $p.ExitCode"
set "RC=%ERRORLEVEL%"
popd
exit /b %RC%
