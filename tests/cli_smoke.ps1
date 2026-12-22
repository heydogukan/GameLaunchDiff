param(
    [Parameter(Mandatory)][string]$Exe,
    [Parameter(Mandatory)][string]$Fixture
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$Exe = (Resolve-Path $Exe).Path
$Fixture = (Resolve-Path $Fixture).Path
$work = Join-Path ([System.IO.Path]::GetTempPath()) ("gld-çalışma-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $work | Out-Null
$process = $null
function Invoke-Gld {
    param([string[]]$CommandArgs, [int]$Expected = 0)
    $result = & $Exe @CommandArgs
    if ($LASTEXITCODE -ne $Expected) {
        throw "Expected exit $Expected, got $LASTEXITCODE ($($CommandArgs -join ' '))"
    }
    $result
}
function Require($Condition, $Message) {
    if (-not $Condition) { throw $Message }
}
try {
    Invoke-Gld -CommandArgs @('--help') | Out-Null
    $version = Invoke-Gld -CommandArgs @('--version')
    Require ($version -match '^\d+\.\d+\.\d+$') "Invalid program version"
    Invoke-Gld -CommandArgs @('invalid-command') -Expected 1 | Out-Null

    $before = Join-Path $work 'before.json'
    $after = Join-Path $work 'after.json'
    $stopped = Join-Path $work 'stopped.json'
    Invoke-Gld -CommandArgs @('capture', $before) | Out-Null
    Invoke-Gld -CommandArgs @('capture', $before) | Out-Null
    $baseline = Get-Content $before -Raw | ConvertFrom-Json
    Require ($baseline.schema_version -eq 2) "Snapshot schema"
    Require ($baseline.processes_complete -and $baseline.processes.Count -gt 0) "Process inventory"
    Require ($null -ne $baseline.elevated) "Capture elevation unavailable"
    Require ($baseline.services_complete -and $baseline.services.Count -gt 0) "Service inventory"
    if ($baseline.drivers_complete) {
        Require ($baseline.drivers.Count -gt 0) "Empty complete driver inventory"
    } else {
        Require ($baseline.warnings.Count -gt 0) "Missing unavailable-driver warning"
    }
    Write-Host "Captured processes=$($baseline.processes.Count); services=$($baseline.services.Count); drivers=$($baseline.drivers.Count); elevated=$($baseline.elevated); driver inventory complete=$($baseline.drivers_complete)"

    # Start and stop a benign fixture, then verify actual process creation and removal.
    $process = Start-Process -FilePath $Fixture -WindowStyle Hidden -PassThru
    Start-Sleep -Milliseconds 300
    Invoke-Gld -CommandArgs @('capture', $after) | Out-Null
    $active = Get-Content $after -Raw | ConvertFrom-Json
    Require (@($active.processes | Where-Object { $_.pid -eq $process.Id }).Count -eq 1) "Fixture PID missing from real capture"
    $delta = Invoke-Gld -CommandArgs @('diff', $before, $after, '--json') | ConvertFrom-Json
    Require ($delta.report_schema_version -eq 1 -and $delta.processes.comparable) "Invalid JSON report"
    Require (@($delta.processes.added_records | Where-Object { $_.pid -eq $process.Id -and $_.name -eq 'gld_test_process.exe' }).Count -eq 1) "Real added process was not detected"
    Stop-Process -Id $process.Id -Force
    Require ($process.WaitForExit(10000)) "Fixture process did not stop"
    Invoke-Gld -CommandArgs @('capture', $stopped) | Out-Null
    $delta = Invoke-Gld -CommandArgs @('diff', $after, $stopped, '--json') | ConvertFrom-Json
    Require (@($delta.processes.removed_records | Where-Object { $_.pid -eq $process.Id -and $_.name -eq 'gld_test_process.exe' }).Count -eq 1) "Real removed process was not detected"
    Invoke-Gld -CommandArgs @('diff', $before, $after) | Out-Null

    # Strict mode and permission mismatch: deterministic synthetic input.
    $partial = Join-Path $work 'partial.json'
    $active.drivers_complete = $false
    $active.elevated = -not $baseline.elevated
    $active | ConvertTo-Json -Depth 12 | Set-Content $partial -Encoding utf8
    $delta = Invoke-Gld -CommandArgs @('diff', $before, $partial, '--json', '--strict') -Expected 3 | ConvertFrom-Json
    Require (-not $delta.drivers.comparable -and -not $delta.services.comparable) "Permission mismatch was not suppressed"
    Require ($delta.drivers.added.Count -eq 0 -and $delta.drivers.removed.Count -eq 0) "False driver changes"
    Require ($delta.services.reason -eq 'capture elevation differs') "Incorrect comparison reason"
    Invoke-Gld -CommandArgs @('diff', $before, $partial, '--json', '--json') -Expected 1 | Out-Null

    $strictFile = Join-Path $work 'strict.json'
    $null = & $Exe capture $strictFile --strict
    $strictCode = $LASTEXITCODE
    $strictCapture = Get-Content $strictFile -Raw | ConvertFrom-Json
    $expectedStrict = if ($strictCapture.processes_complete -and $strictCapture.services_complete -and $strictCapture.drivers_complete) { 0 } else { 3 }
    Require ($strictCode -eq $expectedStrict) "Unexpected strict capture exit code"

    $malformed = Join-Path $work 'malformed.json'
    Set-Content $malformed '{"schema_version":2,' -Encoding utf8
    Invoke-Gld -CommandArgs @('diff', $malformed, $after) -Expected 2 | Out-Null
    Write-Host "CLI lifecycle, Unicode path, replacement, strict mode and malformed input tests passed"
} finally {
    if ($null -ne $process -and -not $process.HasExited) { Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue }
    if ($null -ne $process) { $process.Dispose() }
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
$global:LASTEXITCODE = 0
