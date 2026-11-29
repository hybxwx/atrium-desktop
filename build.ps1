$ErrorActionPreference = "Stop"

# ---- MSVC x64 environment (all paths ASCII) ----
$vsRoot  = "D:\AtriumBuild\VSBuildTools"
$msvcVer = "14.44.35207"
$msvcBin = "$vsRoot\VC\Tools\MSVC\$msvcVer\bin\Hostx64\x64"
$sdkRoot = "C:\Program Files (x86)\Windows Kits\10"
$sdkVer  = "10.0.26100.0"
$cmake   = "D:\AtriumBuild\cmake\bin\cmake.exe"
$ninja   = "$vsRoot\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"

$env:PATH = "$msvcBin;$sdkRoot\bin\$sdkVer\x64;$vsRoot\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;" + $env:PATH
$env:INCLUDE = "$vsRoot\VC\Tools\MSVC\$msvcVer\include;$sdkRoot\Include\$sdkVer\shared;$sdkRoot\Include\$sdkVer\um;$sdkRoot\Include\$sdkVer\winrt;$sdkRoot\Include\$sdkVer\cppwinrt;$sdkRoot\Include\$sdkVer\ucrt"
$env:LIB = "$vsRoot\VC\Tools\MSVC\$msvcVer\lib\x64;$sdkRoot\Lib\$sdkVer\um\x64;$sdkRoot\Lib\$sdkVer\ucrt\x64"
$env:CC = "$msvcBin\cl.exe"
$env:CXX = "$msvcBin\cl.exe"

Write-Output ("cl.exe: " + (Get-Command cl.exe -ErrorAction SilentlyContinue).Source)

$src = "C:\atrium_src\native"
$bld = "$src\build\win-x64-ninja"

# ---- Configure ----
Write-Output "=== CMake configure ==="
& $cmake -S $src -B $bld -G Ninja `
  "-DCMAKE_MAKE_PROGRAM=$ninja" `
  "-DCMAKE_BUILD_TYPE=Release" `
  "-DATRIUM_DEVELOPMENT=OFF" `
  "-DATRIUM_BUILD_TESTS=OFF" 2>&1 | Select-Object -Last 50
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }

# ---- Build ----
Write-Output "=== CMake build ==="
& $cmake --build $bld 2>&1 | Select-Object -Last 80
if ($LASTEXITCODE -ne 0) { throw "CMake build failed ($LASTEXITCODE)" }

Write-Output "=== Result ==="
Get-ChildItem $bld -Filter "Atrium.exe" -Recurse | ForEach-Object { Write-Output ("OK: " + $_.FullName + "  size=" + $_.Length) }
