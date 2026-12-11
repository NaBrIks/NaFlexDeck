param(
    [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release',
    [string]$TargetDir = (Join-Path $env:LOCALAPPDATA 'NaCBORUIDesigner\plugins\NaFlexDeck')
)
$ErrorActionPreference = 'Stop'
Push-Location $PSScriptRoot
try {
    $artifacts = 'C:\GitKOE\esp32\local\builds\NaFlexDeck\designer-plugin'
    & dotnet build 'plugins\NaFlexDeck.DesignerPlugin\NaFlexDeck.DesignerPlugin.csproj' -c $Configuration --artifacts-path $artifacts
    if ($LASTEXITCODE) { throw "Plugin build failed ($LASTEXITCODE)" }

    $binDir = Join-Path $artifacts ("bin\NaFlexDeck.DesignerPlugin\" + $Configuration.ToLowerInvariant())
    New-Item -ItemType Directory -Force -Path $TargetDir | Out-Null
    Copy-Item -Path (Join-Path $binDir '*.dll') -Destination $TargetDir -Force
    $deps = Join-Path $binDir 'NaFlexDeck.DesignerPlugin.deps.json'
    if (Test-Path $deps) { Copy-Item -LiteralPath $deps -Destination $TargetDir -Force }

    Write-Output "Deployed NaFlexDeck.DesignerPlugin to $TargetDir"
} finally {
    Pop-Location
}
