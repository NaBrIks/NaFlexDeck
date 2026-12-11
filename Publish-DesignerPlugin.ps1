param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release',
    [string]$TargetDir = (Join-Path $env:LOCALAPPDATA 'NaCBORUIDesigner\plugins\NaSDeck')
)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $artifacts = 'C:\GitKOE\esp32\local\builds\NaSDeck\designer-plugin'
    & dotnet build 'plugins\NaSDeck.DesignerPlugin\NaSDeck.DesignerPlugin.csproj' -c $Configuration --artifacts-path $artifacts
    if ($LASTEXITCODE) { throw "Plugin build failed ($LASTEXITCODE)" }

    $binDir = Join-Path $artifacts ("bin\NaSDeck.DesignerPlugin\" + $Configuration.ToLowerInvariant())
    New-Item -ItemType Directory -Force -Path $TargetDir | Out-Null
    Copy-Item -Path (Join-Path $binDir '*.dll') -Destination $TargetDir -Force
    $deps = Join-Path $binDir 'NaSDeck.DesignerPlugin.deps.json'
    if (Test-Path $deps) { Copy-Item -LiteralPath $deps -Destination $TargetDir -Force }

    Write-Output "Deployed NaSDeck.DesignerPlugin to $TargetDir"
} finally {
    Pop-Location
}
