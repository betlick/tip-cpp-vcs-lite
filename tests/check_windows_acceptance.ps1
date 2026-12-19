param(
    [string]$Executable = (Join-Path $PSScriptRoot '..\build-msvc\src\Release\vcslite.exe'),
    [switch]$SkipBenchmark
)
$ErrorActionPreference = 'Stop'
$exe = (Resolve-Path -LiteralPath $Executable).Path
$base = Join-Path ([IO.Path]::GetTempPath()) ('vcslite-acceptance-' + [Guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $base

function Check([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw $Message }
}
function Run-Vcs([string]$Root, [int]$Expected, [string]$Arguments) {
    $info = New-Object System.Diagnostics.ProcessStartInfo
    $info.FileName = $exe
    $info.Arguments = $Arguments
    $info.WorkingDirectory = $Root
    $info.UseShellExecute = $false
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $info.StandardOutputEncoding = [Text.Encoding]::UTF8
    $info.StandardErrorEncoding = [Text.Encoding]::UTF8
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $p = [Diagnostics.Process]::Start($info)
    try {
        $stdout = $p.StandardOutput.ReadToEndAsync()
        $stderr = $p.StandardError.ReadToEndAsync()
        $p.WaitForExit()
        $timer.Stop()
        $result = [pscustomobject]@{ Seconds = $timer.Elapsed.TotalSeconds; Out = $stdout.Result; Err = $stderr.Result; Code = $p.ExitCode }
        Check ($result.Code -eq $Expected) "$Arguments returned $($result.Code), expected $Expected. $($result.Out) $($result.Err)"
        return $result
    } finally { $p.Dispose() }
}
function Put([string]$Path, [string]$Value) { [IO.File]::WriteAllText($Path, $Value, [Text.Encoding]::ASCII) }
function Get-Text([string]$Path) { [IO.File]::ReadAllText($Path) }
function New-Repo([string]$Name) {
    $dir = Join-Path $base $Name
    $null = New-Item -ItemType Directory -Path $dir
    $null = Run-Vcs $dir 0 'init'
    return $dir
}

try {
    Write-Host '=== Environment ==='
    Get-CimInstance Win32_OperatingSystem | Select-Object Caption, Version, BuildNumber | Format-List
    Get-CimInstance Win32_Processor | Select-Object Name | Format-List
    Get-CimInstance Win32_ComputerSystem | Select-Object TotalPhysicalMemory | Format-List
    try { Get-PhysicalDisk | Select-Object FriendlyName, MediaType, Size | Format-Table -AutoSize } catch { Write-Host 'Physical disk details unavailable' }
    Write-Host "Test location: $base"
    Write-Host "Executable: $exe"

    Write-Host '=== AT-08: commit and checkout when HEAD cannot be written ==='
    $root = New-Repo 'state-lock'
    $note = Join-Path $root 'note.txt'
    $state = Join-Path $root '.vcslite\state.json'
    Put $note 'one'
    $null = Run-Vcs $root 0 'commit -m first'
    Put $note 'two'
    $null = Run-Vcs $root 0 'commit -m second'
    $before = Get-Text $state
    Put $note 'three'
    # Reads allowed, replacement of state.json denied (no FILE_SHARE_DELETE).
    $lock = [IO.File]::Open($state, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    try {
        $failure = Run-Vcs $root 1 'commit -m blocked'
        Write-Host $failure.Err
        Check ((Get-Text $state) -ceq $before) 'Failed commit changed state'
        Check ((Get-Text $note) -ceq 'three') 'Failed commit changed working data'
        Check (@(Get-ChildItem -LiteralPath (Join-Path $root '.vcslite\commits')).Count -eq 2) 'Failed commit published a version'
        Put $note 'two'
        $failure = Run-Vcs $root 1 'checkout 000001'
        Write-Host $failure.Err
        Check ((Get-Text $state) -ceq $before) 'Failed checkout changed HEAD'
        Check ((Get-Text $note) -ceq 'two') 'Rollback did not restore original bytes'
        Check ($failure.Err -notmatch 'rollback failed') 'Rollback unexpectedly failed'
    } finally { $lock.Dispose() }
    Check ((Run-Vcs $root 0 'status').Out -match 'Working directory is clean') 'Repository not clean after rollback'
    Write-Host 'PASS: failed publication and rollback after HEAD write error'

    Write-Host '=== AT-08: preserved backup when rollback is blocked ==='
    $root = New-Repo 'file-lock'
    $note = Join-Path $root 'note.txt'
    $other = Join-Path $root 'a.txt'
    $state = Join-Path $root '.vcslite\state.json'
    Put $note 'first'
    Put $other 'first-a'
    $null = Run-Vcs $root 0 'commit -m first'
    Put $note 'second'
    Put $other 'second-a'
    $null = Run-Vcs $root 0 'commit -m second'
    $before = Get-Text $state
    $lock = [IO.File]::Open($note, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
    try {
        $failure = Run-Vcs $root 1 'checkout 000001'
        Write-Host $failure.Err
        Check ($failure.Err -match 'rollback failed' -and $failure.Err -match 'backup:') 'Missing rollback/backup diagnostic'
        Check ((Get-Text $state) -ceq $before) 'Failed restore changed HEAD'
        $backups = @(Get-ChildItem -LiteralPath (Join-Path $root '.vcslite\backups') -Directory)
        Check ($backups.Count -eq 1) 'Expected preserved backup'
        Check ($failure.Err.Contains($backups[0].FullName)) 'Backup path not reported'
        Check ((Get-Text (Join-Path $backups[0].FullName 'files\note.txt')) -ceq 'second') 'Backup note differs'
        Check ((Get-Text (Join-Path $backups[0].FullName 'files\a.txt')) -ceq 'second-a') 'Backup other file differs'
    } finally { $lock.Dispose() }
    Write-Host 'PASS: backup retained and HEAD unchanged'

    Write-Host '=== AT-07: reject directory junctions ==='
    $root = New-Repo 'junction'
    $note = Join-Path $root 'note.txt'
    Put $note 'original'
    $null = Run-Vcs $root 0 'commit -m original'
    $state = Join-Path $root '.vcslite\state.json'
    $before = Get-Text $state
    $outside = Join-Path $base 'outside'
    $null = New-Item -ItemType Directory -Path $outside
    $protected = Join-Path $outside 'keep.txt'
    Put $protected 'external'
    $link = Join-Path $root 'redirect'
    $null = New-Item -ItemType Junction -Path $link -Target $outside
    try {
        foreach ($command in @('status', 'commit -m linked', 'checkout 000001 --force')) {
            $failure = Run-Vcs $root 1 $command
            Check ($failure.Err -match 'Reparse point') 'Missing junction diagnostic'
            Check ((Get-Text $protected) -ceq 'external') 'External file changed'
            Check ((Get-Text $note) -ceq 'original') 'Working file changed'
            Check ((Get-Text $state) -ceq $before) 'Junction changed HEAD'
        }
    } finally { [IO.Directory]::Delete($link) }
    Write-Host 'PASS: junction rejected without changing data'

    if ($SkipBenchmark) {
        Remove-Item -LiteralPath $base -Recurse -Force
        return
    }

    Write-Host '=== NFR-03: 1000 files / 100000000 bytes ==='
    $root = New-Repo 'benchmark'
    $bytes = New-Object byte[] 100000
    for ($i = 0; $i -lt 1000; $i++) {
        [IO.File]::WriteAllBytes((Join-Path $root ('file-{0:D4}.bin' -f $i)), $bytes)
    }
    $null = Run-Vcs $root 0 'commit -m baseline'
    $measurements = @()
    for ($i = 1; $i -le 3; $i++) {
        $bytes[0] = [byte]$i
        [IO.File]::WriteAllBytes((Join-Path $root 'file-0000.bin'), $bytes)
        $s = Run-Vcs $root 0 'status'
        $c = Run-Vcs $root 0 ('commit -m version-' + $i)
        $measurements += [pscustomobject]@{ Run = $i; Status_s = $s.Seconds; Commit_s = $c.Seconds; Checkout_s = 0.0 }
    }
    $targets = @('000002', '000003', '000004')
    for ($i = 0; $i -lt 3; $i++) {
        $c = Run-Vcs $root 0 ('checkout ' + $targets[$i])
        $measurements[$i].Checkout_s = $c.Seconds
        $actual = [IO.File]::ReadAllBytes((Join-Path $root 'file-0000.bin'))
        Check ($actual.Length -eq 100000 -and $actual[0] -eq ($i + 1)) 'Restored bytes differ'
        Check ((Run-Vcs $root 0 'status').Out -match 'Working directory is clean') 'Checkout not clean'
    }
    $measurements | Format-Table -AutoSize
    foreach ($row in $measurements) {
        Check ($row.Status_s -le 10 -and $row.Commit_s -le 10 -and $row.Checkout_s -le 10) 'NFR-03: at least one command exceeded 10 seconds'
    }
    Write-Host 'PASS: all nine measurements within 10 seconds'
    Write-Host 'WINDOWS ACCEPTANCE CHECKS PASSED'
    Remove-Item -LiteralPath $base -Recurse -Force
} catch {
    Write-Host "Test data retained for diagnosis: $base"
    throw
}
