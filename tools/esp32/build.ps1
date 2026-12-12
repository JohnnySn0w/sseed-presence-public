[CmdletBinding()]
param(
    [ValidateSet('doctor', 'build', 'package')]
    [string]$Action = 'build',
    [switch]$FreshConfig
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$projectPath = Join-Path $repoRoot 'firmware/esp32-p0'
$outputPath = Join-Path $repoRoot 'scratch/esp-build/p0'
$packagePath = Join-Path $repoRoot 'scratch/esp-build/packages/p0'
$lock = Get-Content (Join-Path $PSScriptRoot 'toolchain.json') -Raw | ConvertFrom-Json

function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed with exit code $LASTEXITCODE" }
}

if ($Action -eq 'doctor') {
    Invoke-Checked 'docker' @('version', '--format', '{{.Server.Version}}')
    Invoke-Checked 'docker' @('run', '--rm', $lock.image, 'idf.py', '--version')
    Write-Output "Project: $projectPath"
    Write-Output "Build output: $outputPath"
    Write-Output 'Windows ports:'
    [System.IO.Ports.SerialPort]::GetPortNames() | Write-Output
    exit 0
}

if ($Action -eq 'build') {
    New-Item -ItemType Directory -Force -Path $outputPath | Out-Null
    # A failed rebuild must not leave an older success marker for packaging.
    Remove-Item -LiteralPath (Join-Path $outputPath 'provenance.json') -ErrorAction SilentlyContinue
    if ($FreshConfig) {
        Remove-Item -LiteralPath (Join-Path $outputPath 'sdkconfig') -ErrorAction SilentlyContinue
    }
    # Only source and build directories enter the container; .env and factory dumps do not.
    Invoke-Checked 'docker' @(
        'run', '--rm',
        '--mount', "type=bind,source=$projectPath,target=/project,readonly",
        '--mount', "type=bind,source=$outputPath,target=/build",
        '-w', '/project', $lock.image,
        'idf.py', '-B', '/build',
        '-DIDF_TARGET=esp32s3', '-DSDKCONFIG=/build/sdkconfig',
        '-DSDKCONFIG_DEFAULTS=/project/sdkconfig.defaults', 'build'
    )
    # Hash the actual inputs as well as recording the surrounding repo revision.
    $inputs = @('CMakeLists.txt', 'sdkconfig.defaults', 'main/CMakeLists.txt', 'main/main.c')
    $sourceHashes = [ordered]@{}
    foreach ($relative in $inputs) {
        $sourceHashes[$relative] = (Get-FileHash (Join-Path $projectPath $relative) -Algorithm SHA256).Hash.ToLowerInvariant()
    }
    $revision = & git -C $repoRoot rev-parse HEAD
    if ($LASTEXITCODE -ne 0) { throw 'Could not identify source revision' }
    [ordered]@{
        project = 'sseed-p0'; target = 'esp32s3'; board = 'waveshare-1.85b-smoke'
        idf = $lock.idf; image = $lock.image; source_revision = $revision
        source_sha256 = $sourceHashes; built_utc = [DateTime]::UtcNow.ToString('o')
    } | ConvertTo-Json -Depth 5 | Set-Content (Join-Path $outputPath 'provenance.json') -Encoding utf8
}

# Package using IDF's own offset/file map, not hardcoded flash offsets.
if (!(Test-Path (Join-Path $outputPath 'provenance.json'))) { throw 'Run build first' }
$flash = Get-Content (Join-Path $outputPath 'flasher_args.json') -Raw | ConvertFrom-Json
$files = @('flasher_args.json', 'flash_args', 'sseed-p0.elf', 'sdkconfig', 'provenance.json')
$files += @($flash.flash_files.PSObject.Properties | ForEach-Object { $_.Value })
New-Item -ItemType Directory -Force -Path $packagePath | Out-Null
$hashes = [ordered]@{}
foreach ($relative in ($files | Select-Object -Unique)) {
    $source = Join-Path $outputPath $relative
    $destination = Join-Path $packagePath $relative
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) { throw "Missing artifact: $relative" }
    New-Item -ItemType Directory -Force -Path (Split-Path $destination) | Out-Null
    Copy-Item -LiteralPath $source -Destination $destination -Force
    $hashes[$relative] = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash.ToLowerInvariant()
}
$hashes | ConvertTo-Json | Set-Content (Join-Path $packagePath 'sha256.json') -Encoding utf8
Write-Output "Build/package ready: $packagePath"
