<#
.SYNOPSIS
  Builds and runs the normalize / reader / store tests (x64), compiling the dictionary first if needed.

.EXAMPLE
  .\tools\test.ps1
  .\tools\test.ps1 -Filter golden -Configuration Release
#>
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',
    [string]$Filter = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$msbuild = & $vswhere -latest -prerelease -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\amd64\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) { throw 'MSBuild not found (is Visual Studio with C++ installed?)' }

& $msbuild (Join-Path $root 'tests\tests.vcxproj') /p:Configuration=$Configuration /p:Platform=x64 /m /nologo /v:minimal
if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }

& (Join-Path $PSScriptRoot 'build-dict.ps1')

$exe = Join-Path $root "_build\x64_$Configuration\jpnorm_tests.exe"
if ($Filter) { & $exe $Filter } else { & $exe }
exit $LASTEXITCODE
