[CmdletBinding()]
param(
    [string] $PluginRoot = (Join-Path $env:ProgramData 'obs-studio\plugins'),
    [switch] $ModernLayout
)

$ErrorActionPreference = 'Stop'
if (Get-Process -Name obs64, obs32 -ErrorAction SilentlyContinue) {
    throw 'Quit OBS Studio before installing OBS RadioSub.'
}

$source = Join-Path $PSScriptRoot 'obs-radiosub'
foreach ($item in @('bin\64bit\obs-radiosub.dll', 'data\engine.json', 'data\worker\obs-radiosub-worker.exe')) {
    if (-not (Test-Path -LiteralPath (Join-Path $source $item) -PathType Leaf)) {
        throw 'Extract the complete Windows ZIP and run this installer next to the obs-radiosub directory.'
    }
}
if (-not (Test-Path -LiteralPath (Join-Path $source 'data\worker\_internal') -PathType Container)) {
    throw 'The extracted ZIP is missing the worker runtime.'
}

$PluginRoot = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($PluginRoot)
$target = Join-Path $PluginRoot 'obs-radiosub'
if (Test-Path -LiteralPath $target) {
    $existing = Get-Item -LiteralPath $target -Force
    if (-not $existing.PSIsContainer -or ($existing.Attributes -band [System.IO.FileAttributes]::ReparsePoint)) {
        throw "Move the existing item at $target before installing."
    }
}

# The staging copy and backups live outside the root OBS scans for plugins.
$parent = Split-Path -Path $PluginRoot -Parent
$stage = Join-Path $parent ('.obs-radiosub-stage-' + [guid]::NewGuid().ToString('N'))
$backup = $null
try {
    New-Item -ItemType Directory -Path $PluginRoot, $stage -Force | Out-Null
    $staged = Join-Path $stage 'obs-radiosub'
    Copy-Item -LiteralPath $source -Destination $staged -Recurse
    if ($ModernLayout) {
        Move-Item -LiteralPath (Join-Path $staged 'bin\64bit\obs-radiosub.dll') -Destination $staged
        Remove-Item -LiteralPath (Join-Path $staged 'bin') -Recurse
    }

    if (Test-Path -LiteralPath $target) {
        $timestamp = (Get-Date).ToUniversalTime().ToString('yyyyMMddTHHmmssZ')
        $suffix = [guid]::NewGuid().ToString('N').Substring(0, 8)
        $backupRoot = Join-Path $parent ('obs-radiosub-backups\' + $timestamp + '-' + $suffix)
        New-Item -ItemType Directory -Path $backupRoot -Force | Out-Null
        $backup = Join-Path $backupRoot 'obs-radiosub'
        Move-Item -LiteralPath $target -Destination $backup
    }
    try {
        Move-Item -LiteralPath $staged -Destination $target
    } catch {
        if ($backup -and -not (Test-Path -LiteralPath $target)) {
            Move-Item -LiteralPath $backup -Destination $target
        }
        throw
    }

    Write-Output "Installed: $target"
    if ($backup) {
        Write-Output "Previous installation: $backup"
    }
} finally {
    if (Test-Path -LiteralPath $stage) {
        Remove-Item -LiteralPath $stage -Recurse -Force
    }
}
