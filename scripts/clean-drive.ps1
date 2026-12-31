[CmdletBinding()]
param(
    [switch]$Apply,
    [string]$ConfigPath = '',
    [string]$LogPath,
    [string]$ReportPath,
    [string]$SummaryPath='',
    [switch]$NoRecycleBin,
    [switch]$SkipResidualScan,
    [switch]$Quiet
)

# disk-janitor - allowlist based Windows junk cleaner for AI agents.
# SAFE BY DEFAULT: without -Apply nothing is deleted (dry run only).
# Every path must live under a fixed allowlist root; everything else is skipped.
# Keep this file ASCII-only: PowerShell 5.1 under a GBK codepage misparses UTF-8 text.

$ErrorActionPreference = 'Stop'

# Resolve the script directory in every invocation mode.
# $PSScriptRoot is empty when the file is dot-sourced or wrapped by a host.
$scriptRoot = $PSScriptRoot
if (-not $scriptRoot) {
    try { $scriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Path } catch { }
}
if (-not $scriptRoot) { $scriptRoot = (Get-Location).Path }

if (-not $ConfigPath) { $ConfigPath = Join-Path $scriptRoot '..\config\targets.json' }
if (-not $LogPath)    { $LogPath    = Join-Path $scriptRoot 'clean.log' }
if (-not $ReportPath) { $ReportPath = Join-Path $scriptRoot 'report.json' }

$script:LogLines = New-Object System.Collections.Generic.List[string]
$script:Errors   = New-Object System.Collections.Generic.List[string]

function Write-Log {
    param([string]$Message)
    $line = '{0} | {1}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $Message
    $script:LogLines.Add($line)
    if (-not $Quiet) { Write-Host $line }
}

function Flush-Log {
    try {
        [System.IO.File]::AppendAllText($LogPath, (($script:LogLines -join [Environment]::NewLine) + [Environment]::NewLine))
    } catch {
        Write-Host ('WARN cannot write log: ' + $_.Exception.Message)
    }
}

function Expand-AnyPath {
    param([string]$Path)
    $expanded = [Environment]::ExpandEnvironmentVariables($Path)
    return [IO.Path]::GetFullPath($expanded)
}

function Get-AllowedRoots {
    $roots = @()
    $candidates = @(
        $env:TEMP,
        (Join-Path $env:WINDIR 'Temp'),
        (Join-Path $env:WINDIR 'Prefetch'),
        (Join-Path $env:WINDIR 'SoftwareDistribution'),
        $env:LOCALAPPDATA,
        $env:APPDATA,
        $env:ProgramData
    )
    foreach ($c in $candidates) {
        if ([string]::IsNullOrWhiteSpace($c)) { continue }
        try { $roots += ((Expand-AnyPath $c).TrimEnd('\') + '\') } catch { }
    }
    return $roots
}

function Test-SafePath {
    param([string]$Path, [ref]$Reason)
    try { $full = Expand-AnyPath $Path } catch { $Reason.Value = 'path cannot be expanded'; return $null }
    $norm = $full.TrimEnd('\')
    if ($norm -eq ([IO.Path]::GetPathRoot($norm)).TrimEnd('\')) { $Reason.Value = 'drive root is forbidden'; return $null }
    if ($Path -like '*..*') { $Reason.Value = 'parent traversal is forbidden'; return $null }

    $lower = $norm.ToLowerInvariant()
    $denied = @()
    foreach ($d in @($env:USERPROFILE, $env:WINDIR, (Join-Path $env:USERPROFILE 'Desktop'),
                     (Join-Path $env:USERPROFILE 'Documents'), (Join-Path $env:USERPROFILE 'Downloads'),
                     (Join-Path $env:USERPROFILE 'Pictures'), (Join-Path $env:USERPROFILE 'Videos'))) {
        if ([string]::IsNullOrWhiteSpace($d)) { continue }
        try { $denied += (Expand-AnyPath $d).TrimEnd('\').ToLowerInvariant() } catch { }
    }
    if ($denied -contains $lower) { $Reason.Value = 'protected user/system folder'; return $null }

    # Append a trailing separator so an exact match of an allowed root also passes.
    $lowerWithSep = $lower + '\'
    foreach ($root in (Get-AllowedRoots)) {
        if ($lowerWithSep.StartsWith($root.ToLowerInvariant(), [StringComparison]::OrdinalIgnoreCase)) { return $full }
    }
    $Reason.Value = 'outside allowlist roots'
    return $null
}

function Measure-Dir {
    param([string]$Path, [array]$ExcludeDirs, [array]$ExcludeFiles)
    $bytes = [long]0; $files = 0; $dirs = 0
    $stack = New-Object System.Collections.Generic.Stack[string]
    $stack.Push($Path)
    while ($stack.Count -gt 0) {
        $cur = $stack.Pop()
        $children = @()
        try { $children = @(Get-ChildItem -LiteralPath $cur -Force -ErrorAction SilentlyContinue) } catch { }
        foreach ($item in $children) {
            if (($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) { continue }
            if ($item.PSIsContainer) {
                $skip = $false
                foreach ($p in $ExcludeDirs) { if ($item.Name -like $p) { $skip = $true; break } }
                if (-not $skip) { $dirs++; $stack.Push($item.FullName) }
            } else {
                $skip = $false
                foreach ($p in $ExcludeFiles) { if ($item.Name -like $p) { $skip = $true; break } }
                if (-not $skip) { $files++; try { $bytes += [long]$item.Length } catch { } }
            }
        }
    }
    return @{ Files = $files; Dirs = $dirs; Bytes = $bytes }
}

function Invoke-Mirror {
    param([string]$Path, [string]$Staging, [array]$ExcludeDirs, [array]$ExcludeFiles)
    if (-not (Test-Path -LiteralPath $Staging)) { New-Item -ItemType Directory -Path $Staging -Force | Out-Null }
    $rcArgs = @($Staging, $Path, '/MIR', '/NJH', '/NJS', '/NDL', '/NC', '/NS', '/NP', '/XJ', '/R:0', '/W:0')
    if ($ExcludeDirs.Count  -gt 0) { $rcArgs += @('/XD') + $ExcludeDirs }
    if ($ExcludeFiles.Count -gt 0) { $rcArgs += @('/XF') + $ExcludeFiles }
    & robocopy @rcArgs | Out-Null
    $code = $LASTEXITCODE
    if ($code -ge 8) {
        $msg = 'WARN robocopy exit {0} on {1}' -f $code, $Path
        Write-Log $msg; $script:Errors.Add($msg)
    }
}

function Remove-MatchedFiles {
    param([string]$Path, [string]$Pattern, [array]$ExcludeFiles)
    $files = @(Get-ChildItem -LiteralPath $Path -Filter $Pattern -File -Force -ErrorAction SilentlyContinue)
    $kept = @(); $bytes = [long]0
    foreach ($f in $files) {
        $skip = $false
        foreach ($p in $ExcludeFiles) { if ($f.Name -like $p) { $skip = $true; break } }
        if ($skip) { continue }
        $kept += $f
        try { $bytes += [long]$f.Length } catch { }
        if ($Apply) {
            try { Remove-Item -LiteralPath $f.FullName -Force -ErrorAction Stop }
            catch {
                $msg = 'WARN locked file skipped: ' + $f.Name
                Write-Log $msg; $script:Errors.Add($msg)
            }
        }
    }
    return @{ Files = $kept.Count; Bytes = $bytes }
}

# ---------- config ----------
if (-not (Test-Path -LiteralPath $ConfigPath)) {
    Write-Host ('ERROR config not found: ' + $ConfigPath); exit 2
}
try {
    $cfg = Get-Content -LiteralPath $ConfigPath -Raw -Encoding UTF8 | ConvertFrom-Json
} catch {
    Write-Host ('ERROR invalid config JSON: ' + $_.Exception.Message); exit 2
}
$excludeDirs  = @($cfg.excludeDirs)
$excludeFiles = @($cfg.excludeFiles)
$sysDrive     = 'C'
if ($cfg.systemDrive) { $sysDrive = ([string]$cfg.systemDrive).TrimEnd(':') }

$staging = Join-Path $scriptRoot '.empty-staging'

Write-Log ('==== disk-janitor start | mode={0} | config={1} ====' -f $(if ($Apply) { 'APPLY' } else { 'DRYRUN' }), $ConfigPath)

try { $freeBefore = [math]::Round((Get-PSDrive -Name $sysDrive).Free / 1GB, 2) } catch { $freeBefore = -1 }

# ---------- resolve and validate targets ----------
$targets = @()
$seen = @{}
foreach ($t in $cfg.targets) {
    $reason = ''
    $full = Test-SafePath -Path ([string]$t.path) -Reason ([ref]$reason)
    if (-not $full) {
        Write-Log ('SKIP unsafe target {0}: {1} ({2})' -f $t.name, $t.path, $reason)
        continue
    }
    if ($seen.ContainsKey($full.ToLowerInvariant())) { continue }
    $seen[$full.ToLowerInvariant()] = $true
    $targets += [pscustomobject]@{
        Name     = [string]$t.name
        Kind     = [string]$t.kind
        Path     = $full
        Pattern  = [string]$t.pattern
        Services = @($t.services)
    }
}

foreach ($t in $targets) {
    $rootPrefix = $t.Path.TrimEnd('\').ToLowerInvariant() + '\'
    if ($staging.ToLowerInvariant().StartsWith($rootPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        Write-Host ('ERROR staging dir is inside target: ' + $t.Name); exit 2
    }
}

$reportTargets = @()
$servicesToRestart = @()
$estimatedBytes = [long]0

try {
    foreach ($t in $targets) {
        if (-not (Test-Path -LiteralPath $t.Path)) {
            Write-Log ('SKIP missing target: ' + $t.Name)
            continue
        }

        $stoppedHere = @()
        if ($Apply -and $t.Services.Count -gt 0) {
            foreach ($svc in $t.Services) {
                try { Stop-Service -Name $svc -Force -ErrorAction Stop; $stoppedHere += $svc; $servicesToRestart += $svc }
                catch { Write-Log ('WARN cannot stop service: ' + $svc) }
            }
        }

        try {
            $stats = $null
            switch ($t.Kind) {
                'mirror' {
                    $stats = Measure-Dir -Path $t.Path -ExcludeDirs $excludeDirs -ExcludeFiles $excludeFiles
                    if ($Apply) { Invoke-Mirror -Path $t.Path -Staging $staging -ExcludeDirs $excludeDirs -ExcludeFiles $excludeFiles }
                }
                'files' {
                    $stats = Remove-MatchedFiles -Path $t.Path -Pattern $t.Pattern -ExcludeFiles $excludeFiles
                }
                default {
                    Write-Log ('SKIP unknown kind: ' + $t.Name)
                }
            }
            if ($stats) {
                $estimatedBytes += [long]$stats.Bytes
                $mb = [math]::Round($stats.Bytes / 1MB, 2)
                Write-Log ('{0}: {1} targets, {2} files, about {3} MB ({4})' -f $(if ($Apply) { 'CLEANED' } else { 'DRYRUN' }), $t.Name, $stats.Files, $mb, $t.Kind)
                $reportTargets += [pscustomobject]@{
                    name = $t.Name; kind = $t.Kind; path = $t.Path
                    files = $stats.Files; dirs = $stats.Dirs
                    bytes = [long]$stats.Bytes; applied = [bool]$Apply
                }
            }
        } finally {
            foreach ($svc in ($stoppedHere | Select-Object -Unique)) {
                try { Start-Service -Name $svc -ErrorAction Stop; Write-Log ('Restarted service: ' + $svc) }
                catch { $msg = 'ERROR cannot restart service: ' + $svc; Write-Log $msg; $script:Errors.Add($msg) }
            }
        }
    }
} finally {
    foreach ($svc in ($servicesToRestart | Select-Object -Unique)) {
        try { Start-Service -Name $svc -ErrorAction SilentlyContinue } catch { }
    }
}

# ---------- recycle bin ----------
if ($Apply -and -not $NoRecycleBin -and $cfg.recycleBin) {
    try { Clear-RecycleBin -Force -ErrorAction Stop; Write-Log 'Recycle bin emptied' }
    catch { Write-Log 'WARN recycle bin already empty or locked' }
}

# ---------- residual scan: report only, NEVER delete ----------
$residual = @()
$reason = ''
if (-not $SkipResidualScan -and $cfg.residualScan -and $cfg.residualScan.enabled) {
    $minGB = [double]$cfg.residualScan.minGB
    $topN  = [int]$cfg.residualScan.top
    foreach ($rootValue in $cfg.residualScan.roots) {
        $root = Test-SafePath -Path ([string]$rootValue) -Reason ([ref]$reason)
        if (-not $root) { continue }
        if (-not (Test-Path -LiteralPath $root)) { continue }
        $children = @(Get-ChildItem -LiteralPath $root -Directory -Force -ErrorAction SilentlyContinue)
        foreach ($child in $children) {
            if (($child.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) { continue }
            $stats = Measure-Dir -Path $child.FullName -ExcludeDirs @() -ExcludeFiles @()
            $gb = [math]::Round($stats.Bytes / 1GB, 2)
            if ($gb -ge $minGB) { $residual += [pscustomobject]@{ gb = $gb; path = $child.FullName } }
        }
    }
    $residual = @($residual | Sort-Object gb -Descending | Select-Object -First $topN)
    Write-Log ('Residual scan (report only): {0} large folders listed' -f $residual.Count)
}

try { $freeAfter = [math]::Round((Get-PSDrive -Name $sysDrive).Free / 1GB, 2) } catch { $freeAfter = -1 }

$report = [ordered]@{
    generatedAt      = (Get-Date).ToString('o')
    mode             = $(if ($Apply) { 'apply' } else { 'dryrun' })
    config           = $ConfigPath
    systemDrive      = $sysDrive
    freeGBBefore     = $freeBefore
    freeGBAfter      = $freeAfter
    freedGB          = [math]::Round($freeAfter - $freeBefore, 2)
    estimatedMB      = [math]::Round($estimatedBytes / 1MB, 2)
    targets          = @($reportTargets)
    residualReportOnly = @($residual)
    errors           = @($script:Errors)
}
try {
    $report | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $ReportPath -Encoding UTF8 -Force
} catch {
    Write-Host ('WARN cannot write report: ' + $_.Exception.Message)
}

# Plain-text summary for the native Win32 front end (one record per line).
if ($SummaryPath) {
    $lines = New-Object System.Collections.Generic.List[string]
    $lines.Add('mode=' + $report.mode)
    $lines.Add('freeGBBefore=' + $report.freeGBBefore)
    $lines.Add('freeGBAfter=' + $report.freeGBAfter)
    $lines.Add('freedGB=' + $report.freedGB)
    $lines.Add('estimatedMB=' + $report.estimatedMB)
    foreach ($rt in $reportTargets) {
        $lines.Add(('target={0}|{1}|{2}|{3}' -f $rt.name, $rt.files, $rt.bytes, $rt.kind))
    }
    foreach ($r in $residual) {
        $p = ([string]$r.path) -replace '\|', ' ' -replace '[\r\n]+', ' '
        $lines.Add(('residual={0}|{1}' -f $r.gb, $p))
    }
    foreach ($e in $script:Errors) {
        $t = ([string]$e) -replace '\|', ' ' -replace '[\r\n]+', ' '
        $lines.Add('error=' + $t)
    }
    try {
        [System.IO.File]::WriteAllLines($SummaryPath, $lines, (New-Object System.Text.UTF8Encoding($false)))
    } catch { }
}

Write-Log ('C: free {0} GB -> {1} GB | estimated {2} MB | errors {3}' -f $freeBefore, $freeAfter, $report.estimatedMB, $script:Errors.Count)
Write-Log ('Report: ' + $ReportPath)
Write-Log '==== disk-janitor end ===='
Flush-Log
exit 0
