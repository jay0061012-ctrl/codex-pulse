[CmdletBinding()]
param(
    [switch]$Preview,
    [switch]$Stress,
    [switch]$Test,
    [switch]$TestWindows,
    [switch]$TestDock,
    [string]$OutDir = (Join-Path $PSScriptRoot 'bin')
)
$ErrorActionPreference = 'Stop'
if (-not (Test-Path -LiteralPath $OutDir -PathType Container)) {
    New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
}
$OutDir = (Resolve-Path -LiteralPath $OutDir).ProviderPath
$build = Join-Path $PSScriptRoot 'build.cmd'
if ($Stress) {
    & $build $OutDir test stress
} elseif ($Test -or $TestWindows -or $TestDock -or $Preview) {
    & $build $OutDir test
} else {
    & $build $OutDir
}
if ($LASTEXITCODE) { throw "Codex Pulse build failed ($LASTEXITCODE)" }
if ($Preview) {
    Push-Location -LiteralPath $OutDir
    try {
        & (Join-Path $OutDir 'app_test.exe') --preview
        if ($LASTEXITCODE) { throw "Could not render previews ($LASTEXITCODE)" }
    } finally {
        Pop-Location
    }
}
