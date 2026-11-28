[CmdletBinding()]
param()

# Self-contained smoke test. Creates a tiny fixture under %TEMP%, verifies
# dry-run deletes nothing, -Apply deletes only allowlisted matches, and that
# excluded directories survive. ASCII-only on purpose.

$ErrorActionPreference = 'Stop'
$script = Join-Path $PSScriptRoot '..\scripts\clean-drive.ps1'
$root   = Join-Path $env:TEMP ('disk-janitor-selftest-' + [guid]::NewGuid().ToString('N'))
$fail   = $false

function Assert([bool]$Condition, [string]$Message) {
    if ($Condition) { Write-Host ('PASS  ' + $Message) }
    else { Write-Host ('FAIL  ' + $Message); $script:fail = $true }
}

try {
    $cache = Join-Path $root 'cache'
    $keepDir = Join-Path $cache 'workbuddy-test'
    $junkDir = Join-Path $cache 'normal'
    New-Item -ItemType Directory -Path $keepDir -Force | Out-Null
    New-Item -ItemType Directory -Path $junkDir -Force | Out-Null
    Set-Content -LiteralPath (Join-Path $keepDir 'keep.json') -Value 'keep' -Encoding ASCII
    Set-Content -LiteralPath (Join-Path $junkDir 'junk.tmp') -Value ('x' * 4096) -Encoding ASCII
    Set-Content -LiteralPath (Join-Path $cache 'loose.tmp') -Value 'junk' -Encoding ASCII

    $cfg = [ordered]@{
        version = 1
        systemDrive = 'C:'
        recycleBin = $false
        excludeDirs = @('workbuddy-*')
        excludeFiles = @()
        targets = @([ordered]@{ name = 'FixtureCache'; kind = 'mirror'; path = $cache })
        residualScan = [ordered]@{ enabled = $false }
    }
    $configPath = Join-Path $root 'config.json'
    $cfg | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $configPath -Encoding UTF8

    $dryReport = Join-Path $root 'dry.json'
    & $script -ConfigPath $configPath -ReportPath $dryReport -LogPath (Join-Path $root 'test.log') -NoRecycleBin -SkipResidualScan -Quiet | Out-Null
    Assert (Test-Path -LiteralPath (Join-Path $junkDir 'junk.tmp')) 'dry-run keeps junk files'
    Assert (Test-Path -LiteralPath (Join-Path $keepDir 'keep.json')) 'dry-run keeps excluded files'
    $dry = Get-Content -LiteralPath $dryReport -Raw -Encoding UTF8 | ConvertFrom-Json
    Assert ($dry.mode -eq 'dryrun') 'dry-run report mode = dryrun'
    Assert ($dry.targets.Count -eq 1) 'dry-run report has one target'

    $applyReport = Join-Path $root 'apply.json'
    & $script -Apply -ConfigPath $configPath -ReportPath $applyReport -LogPath (Join-Path $root 'test.log') -NoRecycleBin -SkipResidualScan -Quiet | Out-Null
    Assert (-not (Test-Path -LiteralPath (Join-Path $junkDir 'junk.tmp'))) 'apply deletes allowlisted junk'
    Assert (-not (Test-Path -LiteralPath (Join-Path $cache 'loose.tmp'))) 'apply deletes loose junk files'
    Assert (Test-Path -LiteralPath (Join-Path $keepDir 'keep.json')) 'apply preserves excluded directory'
    $applied = Get-Content -LiteralPath $applyReport -Raw -Encoding UTF8 | ConvertFrom-Json
    Assert ($applied.mode -eq 'apply') 'apply report mode = apply'
    Assert ($applied.errors.Count -eq 0) 'apply reports no errors'
} catch {
    Write-Host ('FAIL  exception: ' + $_.Exception.Message)
    $fail = $true
} finally {
    if (Test-Path -LiteralPath $root) {
        try { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction Stop } catch { }
    }
}

if ($fail) { Write-Host 'SELFTEST FAILED'; exit 1 }
Write-Host 'SELFTEST PASSED'
exit 0
