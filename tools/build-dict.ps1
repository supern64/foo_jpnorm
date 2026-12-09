<#
.SYNOPSIS
  Compiles IPADIC (third_party\mecab-ipadic, EUC-JP sources) into a UTF-8 MeCab dictionary.

.DESCRIPTION
  Output: _build\dict\ipadic\ with sys.dic, unk.dic, matrix.bin, char.bin, dicrc and a mecabrc
  that points MeCab at its own folder. package.ps1 ships this folder as dict\ in the component;
  the tests load it from the same place. Skips work when the output is newer than the sources
  unless -Force is given.
#>
param([switch]$Force)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$src = Join-Path $root 'third_party\mecab-ipadic'
$out = Join-Path $root '_build\dict\ipadic'
$tool = Join-Path $root '_build\x64_Release\mecab-dict-index.exe'

$sysDic = Join-Path $out 'sys.dic'
if (-not $Force -and (Test-Path $sysDic)) {
    $newestSrc = (Get-ChildItem $src -File | Measure-Object LastWriteTime -Maximum).Maximum
    if ((Get-Item $sysDic).LastWriteTime -gt $newestSrc) { Write-Host "Dictionary up to date: $out"; return }
}

if (-not (Test-Path $tool)) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    $msbuild = & $vswhere -latest -prerelease -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\amd64\MSBuild.exe' | Select-Object -First 1
    & $msbuild (Join-Path $root 'tools\mecab-dict-index\mecab-dict-index.vcxproj') /p:Configuration=Release /p:Platform=x64 /m /nologo /v:minimal
    if ($LASTEXITCODE -ne 0) { throw "Building mecab-dict-index failed ($LASTEXITCODE)" }
}

if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force $out | Out-Null

& $tool -d $src -o $out -f EUC-JP -t UTF-8
if ($LASTEXITCODE -ne 0) { throw "mecab-dict-index failed ($LASTEXITCODE)" }

# Runtime needs dicrc next to the compiled files. Its config-charset line describes dicrc itself.
Copy-Item (Join-Path $src 'dicrc') $out
Set-Content -Path (Join-Path $out 'mecabrc') -Value 'dicdir = $(rcpath)' -Encoding ascii

Get-ChildItem $out | ForEach-Object { '{0,-12} {1,12:N0}' -f $_.Name, $_.Length }
