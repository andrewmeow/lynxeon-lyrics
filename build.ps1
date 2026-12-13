param([switch]$SkipTests)
$ErrorActionPreference='Stop'
$previous = @($env:PATH, $env:INCLUDE, $env:LIB)
Push-Location $PSScriptRoot
try {
    if ((Get-FileHash vendor\json.hpp -Algorithm SHA256).Hash -ne '9BEA4C8066EF4A1C206B2BE5A36302F8926F7FDC6087AF5D20B417D0CF103EA6') {
        throw 'Expected the original nlohmann/json 3.11.3 header.'
    }
    $pf=[Environment]::GetFolderPath('ProgramFilesX86')
    $vs=& "$pf\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs){throw 'MSVC not found'}
    $vc=(Get-ChildItem "$vs\VC\Tools\MSVC" -Directory | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1).FullName
    $sdk="$pf\Windows Kits\10"
    $v=(Get-ChildItem "$sdk\Include" -Directory | Where-Object {Test-Path "$($_.FullName)\um\winhttp.h"} | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1).Name
    $env:PATH="$vc\bin\Hostx64\x86;$sdk\bin\$v\x86;$env:PATH"
    $env:INCLUDE="$vc\include;$sdk\Include\$v\um;$sdk\Include\$v\shared;$sdk\Include\$v\ucrt"
    $env:LIB="$vc\lib\x86;$sdk\Lib\$v\um\x86;$sdk\Lib\$v\ucrt\x86"
    New-Item -ItemType Directory -Force out | Out-Null
    $flags=@('/nologo','/I.','/Isrc','/std:c++17','/W4','/utf-8','/EHsc','/MT','/permissive-','/DUNICODE','/D_UNICODE','/D_WIN32_WINNT=0x0A00','/Foout\')
    if(!$SkipTests){
     cl.exe @flags /Od tests\tests.cpp /Fe:out\tests.exe /link bcrypt.lib winhttp.lib
     if($LASTEXITCODE){throw 'Tests build failed'}
     & .\out\tests.exe
     if($LASTEXITCODE){throw 'Tests failed'}
     cl.exe @flags /Od tests\test-offline.cpp /Fe:out\test-offline.exe /link user32.lib gdi32.lib comctl32.lib comdlg32.lib bcrypt.lib winhttp.lib
     if($LASTEXITCODE){throw 'Offline tests build failed'}
     & .\out\test-offline.exe
     if($LASTEXITCODE){throw 'Offline tests failed'}
    }
    cl.exe @flags /O2 /LD src\plugin.cpp /Fe:out\gen_lyrics.dll /link user32.lib gdi32.lib comctl32.lib comdlg32.lib bcrypt.lib winhttp.lib /DYNAMICBASE /NXCOMPAT
    if ($LASTEXITCODE) { throw 'Plugin build failed' }
    $exports = dumpbin.exe /exports out\gen_lyrics.dll
    if ($LASTEXITCODE -or !($exports -match '\bwinampGetGeneralPurposePlugin\b')) {
        throw 'Missing Winamp plug-in export'
    }
    $headers = dumpbin.exe /headers out\gen_lyrics.dll
    if ($LASTEXITCODE -or !($headers -match '14C machine')) { throw 'Expected an x86 DLL' }
    New-Item -ItemType Directory -Force out\package | Out-Null
    Copy-Item out\gen_lyrics.dll,README.md,LICENSE,vendor\LICENSE.json.txt out\package
    New-Item -ItemType Directory -Force out\package\docs\images | Out-Null
    Copy-Item docs\README.ru.md out\package\docs
    Copy-Item docs\images\lyrics.png,docs\images\search.png out\package\docs\images
    Write-Output 'Ready: out\package\gen_lyrics.dll (x86)'
} finally {
    $env:PATH, $env:INCLUDE, $env:LIB = $previous
    Pop-Location
}
