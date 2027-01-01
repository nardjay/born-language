@echo off
rem Build the Born compiler on Windows.
rem Uses MinGW g++ if available, otherwise MSVC cl.
setlocal
where g++ >nul 2>nul
if %errorlevel%==0 (
  echo Building born.exe with g++...
  g++ -O2 -std=c++17 -o born.exe src\born.cpp
  if %errorlevel% neq 0 exit /b %errorlevel%
  echo Built born.exe
  exit /b 0
)
where cl >nul 2>nul
if %errorlevel%==0 (
  echo Building born.exe with MSVC cl...
  cl /O2 /std:c++17 /EHsc /Fe:born.exe src\born.cpp
  if %errorlevel% neq 0 exit /b %errorlevel%
  echo Built born.exe
  exit /b 0
)
echo No C++ compiler found. Install MinGW-w64 g++ or Visual Studio Build Tools,
echo then run build.bat again.
exit /b 1
