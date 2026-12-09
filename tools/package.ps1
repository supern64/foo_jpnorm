<#
.SYNOPSIS
  Builds foo_jpnorm (x64) and packs it into a .fb2k-component.

.DESCRIPTION
  Package layout (x64-only, DLL at the archive root; foobar2000 x64 installs the whole tree
  into user-components-x64\foo_jpnorm\):
    foo_jpnorm.dll
    licenses\*.txt
    dict\               compiled UTF-8 IPADIC (tools\build-dict.ps1) + mecabrc
  A Debug package also carries the .pdb. Output goes to _dist\.

.EXAMPLE
  .\tools\package.ps1
  .\tools\package.ps1 -Configuration Debug -NoBuild
#>
param(
    [ValidateSet('Release', 'Debug')]
    [string]$Configuration = 'Release',
    [switch]$NoBuild
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root "_build\x64_$Configuration"
$distDir = Join-Path $root '_dist'

if (-not $NoBuild) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $msbuild = & $vswhere -latest -prerelease -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\amd64\MSBuild.exe' | Select-Object -First 1
    if (-not $msbuild) { throw 'MSBuild not found (is Visual Studio with C++ installed?)' }
    & $msbuild (Join-Path $root 'foo_jpnorm.sln') /p:Configuration=$Configuration /p:Platform=x64 /m /nologo /v:minimal
    if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }
}

$dll = Join-Path $buildDir 'foo_jpnorm.dll'
if (-not (Test-Path $dll)) { throw "Missing $dll; build first or drop -NoBuild" }

# archive path -> source file
$entries = [ordered]@{ 'foo_jpnorm.dll' = $dll }
if ($Configuration -eq 'Debug') { $entries['foo_jpnorm.pdb'] = Join-Path $buildDir 'foo_jpnorm.pdb' }
Get-ChildItem (Join-Path $root 'licenses') -File | ForEach-Object { $entries["licenses/$($_.Name)"] = $_.FullName }
& (Join-Path $PSScriptRoot 'build-dict.ps1')
$dictDir = Join-Path $root '_build\dict\ipadic'
foreach ($f in 'sys.dic', 'unk.dic', 'matrix.bin', 'char.bin', 'dicrc', 'mecabrc') {
    $p = Join-Path $dictDir $f
    if (-not (Test-Path $p)) { throw "Missing dictionary file $p" }
    $entries["dict/$f"] = $p
}

New-Item -ItemType Directory -Force $distDir | Out-Null
$suffix = if ($Configuration -eq 'Debug') { '-debug' } else { '' }
$out = Join-Path $distDir "foo_jpnorm$suffix.fb2k-component"
if (Test-Path $out) { Remove-Item $out }

# ZipFile with explicit entry names: Compress-Archive on Windows PowerShell writes '\' separators.
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::Open($out, 'Create')
try {
    foreach ($name in $entries.Keys) {
        [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $entries[$name], $name, 'Optimal')
    }
}
finally { $zip.Dispose() }

Write-Host "Packed $($entries.Count) files -> $out"
