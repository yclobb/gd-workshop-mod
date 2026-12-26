@echo off
rem Windows build. Needs: Geode SDK (GEODE_SDK env var), Geode CLI on PATH, VS 2022 Build Tools, LLVM (clang-cl).
rem The .geode file ends up in build\. Set INSTALL=1 to also install it into your Geometry Dash.
cd /d "%~dp0"
if not defined GEODE_SDK ( echo Set GEODE_SDK to your Geode SDK folder first. & exit /b 1 )
where clang-cl >nul 2>nul || set "PATH=C:\Program Files\LLVM\bin;%PATH%"
where cl >nul 2>nul || call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set DONT=ON
if "%INSTALL%"=="1" set DONT=OFF
cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_CXX_SCAN_FOR_MODULES=OFF -DFMT_MODULE=OFF -DGEODE_DONT_INSTALL_MODS=%DONT% || exit /b 1
cmake --build build || exit /b 1
