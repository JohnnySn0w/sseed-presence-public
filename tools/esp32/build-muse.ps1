[CmdletBinding()]
param([string]$MusePath = '', [switch]$FreshConfig, [ValidateRange(1,16)][int]$Jobs = 4)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
if (!$MusePath) { $MusePath = Join-Path (Split-Path $repoRoot) 'muse-gadget-sdk' }
$MusePath = (Resolve-Path $MusePath).Path
$revision = '1b894f551e64416e2844452ec6056ec56d6a10f1'
$workPath = Join-Path $repoRoot 'scratch/esp-build/muse-185b'
$overlayPath = Join-Path $repoRoot 'firmware/muse-185b'
$packagePath = Join-Path $workPath 'package'
$image = (Get-Content (Join-Path $PSScriptRoot 'toolchain.json') -Raw | ConvertFrom-Json).image
New-Item -ItemType Directory -Force -Path $workPath | Out-Null
$inputHashes = [ordered]@{}
Get-ChildItem -LiteralPath $overlayPath -File | ForEach-Object {
    $inputHashes[$_.Name] = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
}
& git -C $MusePath archive --format=zip -o (Join-Path $workPath 'sdk.zip') $revision
if ($LASTEXITCODE) { throw 'Cannot archive the pinned Muse revision' }
$containerArgs = @('run', '--rm', '--env', "CMAKE_BUILD_PARALLEL_LEVEL=$Jobs", '--mount', 'type=volume,source=sseed-presence-muse-185b,target=/work', '--mount', "type=bind,source=$workPath,target=/export", '--mount', "type=bind,source=$overlayPath,target=/port,readonly", $image)
& docker @containerArgs python3 /port/prepare.py /export/sdk.zip /port /work/source
if ($LASTEXITCODE) { throw 'Muse overlay preparation failed' }
& docker @containerArgs python3 /port/test_live_sleep.py --verify-mutations /work/source/esp32 -v
if ($LASTEXITCODE) { throw 'Muse Live sleep regression failed' }
$outputPath = Join-Path $workPath 'build'
New-Item -ItemType Directory -Force -Path $outputPath | Out-Null
Remove-Item -LiteralPath (Join-Path $outputPath 'provenance.json') -ErrorAction SilentlyContinue
if ($FreshConfig) {
    & docker @containerArgs python3 -c 'from pathlib import Path; Path("/work/build/sdkconfig").unlink(missing_ok=True)'
    if ($LASTEXITCODE) { throw 'Could not reset generated configuration' }
}
& docker @containerArgs idf.py -C /work/source/esp32 -B /work/build '-DIDF_TARGET=esp32s3' '-DSDKCONFIG=/work/build/sdkconfig' '-DSDKCONFIG_DEFAULTS=/work/source/esp32/sdkconfig.defaults;/work/source/esp32/devices/sdkconfig.muse;/work/source/esp32/devices/sdkconfig.muse-waveshare-s3-185b' build
if ($LASTEXITCODE) { throw 'Muse 1.85B build failed' }
& docker @containerArgs python3 /port/export_build.py
if ($LASTEXITCODE) { throw 'Muse artifact export failed' }
# T-7683: the component manager re-solves on a fresh build (its first CMake pass
# runs before sdkconfig exists), so the committed lock is never enforced. Fail
# when the resolved lock differs from it instead of shipping silent drift;
# refresh the lock deliberately (firmware/muse-185b/README.md) when it does.
$resolvedLock = Get-Content -LiteralPath (Join-Path $outputPath 'dependencies.lock') -Raw
$committedLock = Get-Content -LiteralPath (Join-Path $overlayPath 'dependencies.lock') -Raw
$resolvedLines = $resolvedLock.Replace("`r`n", "`n") -split "`n"
$committedLines = $committedLock.Replace("`r`n", "`n") -split "`n"
if (($resolvedLines -join "`n") -cne ($committedLines -join "`n")) {
    $pick = { param($lines) $name = ''; foreach ($line in $lines) { if ($line -cmatch '^  (\S+):$') { $name = $Matches[1] } elseif ($line -cmatch '^    version: (\S+)') { "$name $($Matches[1])" } } }
    $versionDiff = Compare-Object (& $pick $committedLines) (& $pick $resolvedLines) -CaseSensitive
    if ($versionDiff) {
        $versionDiff | Format-Table -AutoSize | Out-String | Write-Output
    } else {
        # Same versions, so only hashes/URLs/manifest_hash differ: show where.
        $n = [Math]::Max($committedLines.Count, $resolvedLines.Count)
        for ($i = 0; $i -lt $n; $i++) {
            $c = if ($i -lt $committedLines.Count) { $committedLines[$i] } else { '<end of file>' }
            $r = if ($i -lt $resolvedLines.Count) { $resolvedLines[$i] } else { '<end of file>' }
            if ($c -cne $r) { Write-Output "first difference at line $($i + 1):`n  committed: $c`n  resolved:  $r"; break }
        }
    }
    Write-Output 'Resolved lock: scratch/esp-build/muse-185b/build/dependencies.lock (CI uploads it as the muse-185b-lock artifact on failure).'
    throw 'Resolved dependencies.lock differs from firmware/muse-185b/dependencies.lock (component drift); refresh the lock'
}
$config = Get-Content (Join-Path $outputPath 'sdkconfig') -Raw
if ($config -notmatch '(?m)^CONFIG_MUSE_BOARD_WAVESHARE_S3_185B=y$' -or $config -notmatch '(?m)^CONFIG_GADGET_SDK_TOKEN=""$') {
    throw 'Generated configuration must select B and contain no SDK token'
}
$hashes = [ordered]@{}
Get-ChildItem -LiteralPath $overlayPath -File | ForEach-Object {
    $hashes[$_.Name] = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
}
if (($hashes | ConvertTo-Json -Compress) -ne ($inputHashes | ConvertTo-Json -Compress)) {
    throw 'Overlay changed during build; rebuild before packaging'
}
[ordered]@{ project='muse-gadget'; board='waveshare_s3_185b'; upstream_revision=$revision; image=$image; overlay_sha256=$hashes; built_utc=[DateTime]::UtcNow.ToString('o') } |
    ConvertTo-Json -Depth 5 | Set-Content (Join-Path $outputPath 'provenance.json') -Encoding utf8
$flash = Get-Content (Join-Path $outputPath 'flasher_args.json') -Raw | ConvertFrom-Json
$files = @('flasher_args.json', 'flash_args', 'muse-gadget.elf', 'sdkconfig', 'provenance.json')
$files += @($flash.flash_files.PSObject.Properties | ForEach-Object { $_.Value })
New-Item -ItemType Directory -Force -Path $packagePath | Out-Null
$artifactHashes = [ordered]@{}
foreach ($relative in ($files | Select-Object -Unique)) {
    $source = Join-Path $outputPath $relative
    $destination = Join-Path $packagePath $relative
    New-Item -ItemType Directory -Force -Path (Split-Path $destination) | Out-Null
    Copy-Item -LiteralPath $source -Destination $destination -Force
    $artifactHashes[$relative] = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash.ToLowerInvariant()
}
Copy-Item -LiteralPath (Join-Path $outputPath 'dependencies.lock') -Destination (Join-Path $packagePath 'dependencies.lock') -Force
$artifactHashes['dependencies.lock'] = (Get-FileHash -LiteralPath (Join-Path $packagePath 'dependencies.lock') -Algorithm SHA256).Hash.ToLowerInvariant()
$artifactHashes | ConvertTo-Json | Set-Content (Join-Path $packagePath 'sha256.json') -Encoding utf8
Write-Output "Muse 1.85B package: $packagePath"
