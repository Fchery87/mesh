param(
    [ValidateSet('debug', 'release', 'Debug', 'Release')]
    [string]$Configuration = 'release',
    [ValidateRange(1, 10)]
    [int]$Strictness = 10,
    [string]$PluginPath = ''
)

$ErrorActionPreference = 'Stop'

function Get-FileSha256([string]$Path) {
    $stream = [System.IO.File]::OpenRead($Path)
    $sha256 = [System.Security.Cryptography.SHA256]::Create()
    try {
        $hash = $sha256.ComputeHash($stream)
        return ([System.BitConverter]::ToString($hash) -replace '-', '')
    } finally {
        $sha256.Dispose()
        $stream.Dispose()
    }
}

$repoRoot = Split-Path -Parent $PSScriptRoot
$version = '1.0.4'
$expectedZipSha256 = 'C08E61CE3B96DB41636F8EC7E76F4C7E2C13EBDAC7FA1B5A1F52B4F32EC715AB'
$expectedExeSha256 = 'F4AC5C31C5544A434F73E686B816861D92C22AE849D69AD693681CBC9522FCD8'
$toolsDir = Join-Path $repoRoot 'build\tools'
$archive = Join-Path $toolsDir "pluginval_v$version`_Windows.zip"
$installDir = Join-Path $toolsDir "pluginval-$version"
$pluginval = Join-Path $installDir 'pluginval.exe'

$needsInstall = $true
if (Test-Path $pluginval -PathType Leaf) {
    $cachedExeSha256 = Get-FileSha256 $pluginval
    if ($cachedExeSha256 -eq $expectedExeSha256) {
        $needsInstall = $false
    } else {
        Write-Warning "Cached pluginval.exe SHA-256 mismatch ($cachedExeSha256); re-installing."
    }
}

if ($needsInstall) {
    New-Item -ItemType Directory -Force $toolsDir | Out-Null
    $needDownload = $true
    if (Test-Path $archive -PathType Leaf) {
        if ((Get-FileSha256 $archive) -eq $expectedZipSha256) {
            $needDownload = $false
        } else {
            Remove-Item $archive -Force
        }
    }
    if ($needDownload) {
        Write-Host "Downloading pluginval v$version from the official Tracktion release..."
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        $tempArchive = Join-Path $toolsDir ("pluginval_v$version`_download-" + [System.Guid]::NewGuid().ToString('N') + '.zip')
        try {
            Invoke-WebRequest -UseBasicParsing `
                -Uri "https://github.com/Tracktion/pluginval/releases/download/v$version/pluginval_Windows.zip" `
                -OutFile $tempArchive
            $actualZipSha256 = Get-FileSha256 $tempArchive
            if ($actualZipSha256 -ne $expectedZipSha256) {
                throw "pluginval archive SHA-256 mismatch: expected $expectedZipSha256, got $actualZipSha256"
            }
            if (Test-Path $archive) {
                Remove-Item $archive -Recurse -Force
            }
            Move-Item $tempArchive $archive
        } finally {
            if (Test-Path $tempArchive) {
                Remove-Item $tempArchive -Force
            }
        }
    }

    $stagingDir = Join-Path $toolsDir ("pluginval-$version-staging-" + [System.Guid]::NewGuid().ToString('N'))
    try {
        Expand-Archive -Path $archive -DestinationPath $stagingDir -Force
        $stagedExe = Join-Path $stagingDir 'pluginval.exe'
        if (-not (Test-Path $stagedExe -PathType Leaf)) {
            throw "pluginval.exe missing after archive extraction"
        }
        $actualExeSha256 = Get-FileSha256 $stagedExe
        if ($actualExeSha256 -ne $expectedExeSha256) {
            throw "pluginval.exe SHA-256 mismatch: expected $expectedExeSha256, got $actualExeSha256"
        }
        if (Test-Path $installDir) {
            Remove-Item $installDir -Recurse -Force
        }
        Move-Item $stagingDir $installDir
    } finally {
        if (Test-Path $stagingDir) {
            Remove-Item $stagingDir -Recurse -Force
        }
    }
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
