param(
    [ValidateSet('debug', 'release', 'Debug', 'Release')]
    [string]$Configuration = 'release',
    [int]$Strictness = 10,
    [string]$PluginPath = ''
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$version = '1.0.4'
$expectedSha256 = 'C08E61CE3B96DB41636F8EC7E76F4C7E2C13EBDAC7FA1B5A1F52B4F32EC715AB'
$toolsDir = Join-Path $repoRoot 'build\tools'
$archive = Join-Path $toolsDir "pluginval_v$version`_Windows.zip"
$installDir = Join-Path $toolsDir "pluginval-$version"
$pluginval = Join-Path $installDir 'pluginval.exe'

if (-not (Test-Path $pluginval)) {
    New-Item -ItemType Directory -Force $toolsDir | Out-Null
    Write-Host "Downloading pluginval v$version from the official Tracktion release..."
    Invoke-WebRequest -Uri "https://github.com/Tracktion/pluginval/releases/download/v$version/pluginval_Windows.zip" -OutFile $archive
    $actualSha256 = (Get-FileHash $archive -Algorithm SHA256).Hash
    if ($actualSha256 -ne $expectedSha256) {
        Remove-Item $archive -Force
        throw "pluginval SHA-256 mismatch: expected $expectedSha256, got $actualSha256"
    }
    Expand-Archive -Path $archive -DestinationPath $installDir -Force
}

if (-not $PluginPath) {
    if ($Configuration -match 'debug') {
        $buildType = 'Debug'
    } else {
        $buildType = 'Release'
    }
    $configDir = $Configuration.ToLowerInvariant()
    $PluginPath = Join-Path $repoRoot "build\$configDir\plugin\Mesh_artefacts\$buildType\VST3\Mesh.vst3"
}

if (-not (Test-Path $PluginPath)) {
    throw "Mesh.vst3 not found at $PluginPath. Build the plugin first."
}

$logDir = Join-Path $repoRoot "build\pluginval-logs\$($Configuration.ToLowerInvariant())"
New-Item -ItemType Directory -Force $logDir | Out-Null

Write-Host "Validating $PluginPath with pluginval v$version (strictness $Strictness)..."
& $pluginval --strictness-level $Strictness `
    --sample-rates 44100,48000,88200,96000,192000 `
    --block-sizes 1,7,32,64,128,512,1024,4096 `
    --timeout-ms 120000 `
    --output-dir $logDir `
    $PluginPath

exit $LASTEXITCODE
