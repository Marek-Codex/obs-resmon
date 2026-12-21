<#
.SYNOPSIS
    Seeds .deps\obs and .deps\qt6 for OBS Resource Monitor from sibling obs-health\.deps or obs-autoconfig\.deps.
#>
[CmdletBinding()]
param()

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$DepsDir = Join-Path $RepoRoot ".deps"
$ParentDir = Split-Path -Parent $RepoRoot

if ((Test-Path (Join-Path $DepsDir "obs\include\obs.h")) -and
    (Test-Path (Join-Path $DepsDir "qt6\lib\cmake\Qt6\Qt6Config.cmake"))) {
    Write-Host "[bootstrap] .deps already present."
    exit 0
}

$Candidates = @(
    (Join-Path $ParentDir "obs-health\.deps"),
    (Join-Path $ParentDir "obs-autoconfig\.deps")
) | Where-Object {
    (Test-Path (Join-Path $_ "obs\include\obs.h")) -and
    (Test-Path (Join-Path $_ "qt6\lib\cmake\Qt6\Qt6Config.cmake"))
}

$SiblingDeps = $Candidates | Select-Object -First 1
if ($SiblingDeps) {
    Write-Host "[bootstrap] Copying OBS 33 + Qt 6.11.1 deps from $SiblingDeps..."
    New-Item -ItemType Directory -Force -Path $DepsDir | Out-Null
    Copy-Item -Path (Join-Path $SiblingDeps "obs") -Destination (Join-Path $DepsDir "obs") -Recurse -Force
    Copy-Item -Path (Join-Path $SiblingDeps "qt6") -Destination (Join-Path $DepsDir "qt6") -Recurse -Force
    Write-Host "[bootstrap] Seeded .deps successfully."
    exit 0
}

throw "No sibling .deps found (obs-health\.deps or obs-autoconfig\.deps). Provide .deps\obs and .deps\qt6."
