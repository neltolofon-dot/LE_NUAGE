#requires -Version 5.1
<#
.SYNOPSIS
    Build, test and run the Nimbus engine scenes on Windows with MinGW-w64, Qt 6 and Ninja.

.DESCRIPTION
    Produces a clean out-of-tree Debug build with warnings treated as errors.
    Qt and OpenSSL prefixes default to CMAKE_PREFIX_PATH and OPENSSL_ROOT_DIR.

.EXAMPLE
    $env:CMAKE_PREFIX_PATH = 'C:\Qt\6.12.1\mingw_64'
    $env:OPENSSL_ROOT_DIR = 'C:\Qt\Tools\mingw1510_64\opt'
    .\scripts\build-windows.ps1 -Clean
#>
[CmdletBinding()]
param(
    [string]$BuildDir = (Join-Path (Split-Path -Parent $PSScriptRoot) 'build-windows'),
    [string]$QtPrefix = $env:CMAKE_PREFIX_PATH,
    [string]$OpenSslRoot = $env:OPENSSL_ROOT_DIR,
    [switch]$SkipTests,
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

foreach ($tool in 'cmake', 'g++', 'ninja') {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        throw "$tool not found in PATH. Add C:\Qt\Tools\CMake_64\bin, C:\Qt\Tools\mingw1510_64\bin and C:\Qt\Tools\Ninja."
    }
}
if (-not $QtPrefix) {
    throw 'Set CMAKE_PREFIX_PATH, for example C:\Qt\6.12.1\mingw_64.'
}
if (-not $OpenSslRoot) {
    throw 'Set OPENSSL_ROOT_DIR, for example C:\Qt\Tools\mingw1510_64\opt.'
}
if ($Clean -and (Test-Path $BuildDir)) {
    $resolvedBuild = [IO.Path]::GetFullPath($BuildDir).TrimEnd('\','/')
    $resolvedRoot = [IO.Path]::GetFullPath($root).TrimEnd('\','/')
    if (-not $resolvedBuild.StartsWith($resolvedRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase) -or
        -not ([IO.Path]::GetFileName($resolvedBuild) -like 'build*') -or
        -not (Test-Path (Join-Path $resolvedBuild 'CMakeCache.txt')) -or
        ((Get-Item -LiteralPath $resolvedBuild).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw 'Refusing to clean a directory that is not a recognized in-repository CMake build.'
    }
    Remove-Item -LiteralPath $resolvedBuild -Recurse -Force
}

cmake -S $root -B $BuildDir -G Ninja `
    -DCMAKE_BUILD_TYPE=Debug `
    -DCMAKE_CXX_COMPILER=g++ `
    -DCMAKE_PREFIX_PATH="$QtPrefix" `
    -DOPENSSL_ROOT_DIR="$OpenSslRoot" `
    -DNIMBUS_WERROR=ON
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }

cmake --build $BuildDir -j ([Environment]::ProcessorCount)
if ($LASTEXITCODE -ne 0) { throw 'Build failed.' }

if (-not $SkipTests) {
    ctest --test-dir $BuildDir --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw 'Tests failed.' }
}

& (Join-Path $BuildDir 'hotes.exe') --scene all --seed 20261209
if ($LASTEXITCODE -ne 0) { throw 'hotes scenes failed.' }

Write-Host "Build, tests and hotes scenes succeeded in $BuildDir"
