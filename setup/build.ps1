# [CUSTOM] Builds Atrium-Setup.exe: the payload zip goes in as a resource, and the setup program
# around it is a plain Win32 application with no runtime of its own.
param(
    [string]$Output = 'C:\atrium_src\setup\Atrium-Setup.exe'
)

$vsRoot = 'D:\AtriumBuild\VSBuildTools'
$msvcVer = '14.44.35207'
$sdkRoot = 'C:\Program Files (x86)\Windows Kits\10'
$sdkVer = '10.0.26100.0'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

if (-not (Test-Path (Join-Path $here 'payload.zip'))) {
    Write-Error 'payload.zip is missing; run make_payload.ps1 first.'
    exit 1
}

$env:PATH = "$vsRoot\VC\Tools\MSVC\$msvcVer\bin\Hostx64\x64;$sdkRoot\bin\$sdkVer\x64;$env:PATH"
$env:INCLUDE = "$vsRoot\VC\Tools\MSVC\$msvcVer\include;$sdkRoot\Include\$sdkVer\shared;$sdkRoot\Include\$sdkVer\um;$sdkRoot\Include\$sdkVer\winrt;$sdkRoot\Include\$sdkVer\cppwinrt;$sdkRoot\Include\$sdkVer\ucrt"
$env:LIB = "$vsRoot\VC\Tools\MSVC\$msvcVer\lib\x64;$sdkRoot\Lib\$sdkVer\um\x64;$sdkRoot\Lib\$sdkVer\ucrt\x64"

Push-Location $here
try {
    Write-Output 'resource compiler...'
    & rc.exe /nologo /fo setup.res setup.rc
    if ($LASTEXITCODE -ne 0) { Write-Error 'rc failed'; exit 1 }

    Write-Output 'compiling...'
    & cl.exe /nologo /std:c++20 /O2 /EHsc /W3 /MT /utf-8 /DUNICODE /D_UNICODE `
        /Fe:Atrium-Setup.exe main.cpp setup.res /link /SUBSYSTEM:WINDOWS /MACHINE:X64 `
        shlwapi.lib ole32.lib shell32.lib comctl32.lib uuid.lib oleaut32.lib user32.lib gdi32.lib advapi32.lib
    if ($LASTEXITCODE -ne 0) { Write-Error 'cl failed'; exit 1 }

    if (Test-Path $Output) {
        Copy-Item $Output $Output -Force -ErrorAction SilentlyContinue
    }
    $built = Join-Path $here 'Atrium-Setup.exe'
    if ((Split-Path $Output) -ne $here) {
        Copy-Item $built $Output -Force
    }
    Write-Output ("built: " + $Output + "  " + [math]::Round((Get-Item $Output).Length / 1MB, 1) + " MB")
}
finally {
    Pop-Location
}
