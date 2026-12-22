# Run ONLY on a disposable Windows GitHub-hosted CI VM.
# The temporary, non-administrator local account is removed in finally.
param([Parameter(Mandatory)][string]$Exe)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$Exe = (Resolve-Path $Exe).Path
$identity = [Security.Principal.WindowsIdentity]::GetCurrent()
$principal = [Security.Principal.WindowsPrincipal]::new($identity)
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Standard-user smoke test requires an elevated CI runner to create its temporary account.'
}
$account = $null
$name = 'gldci' + [guid]::NewGuid().ToString('N').Substring(0,10)
$work = Join-Path $env:PUBLIC ("gld-ci-" + [guid]::NewGuid().ToString('N'))
try {
    # A unique, high-entropy one-use password is never printed or stored.
    $secret = ConvertTo-SecureString ('A!a9' + [guid]::NewGuid().ToString('N')) -AsPlainText -Force
    $account = New-LocalUser -Name $name -Password $secret -Description 'Disposable GameLaunchDiff CI test user'
    $users = Get-LocalGroup -SID ([Security.Principal.SecurityIdentifier]::new('S-1-5-32-545'))
    if (-not (Get-LocalGroupMember -Group $users.Name | Where-Object { $_.SID -eq $account.SID })) {
        Add-LocalGroupMember -Group $users.Name -Member $account
    }
    New-Item -ItemType Directory -Path $work | Out-Null
    $copy = Join-Path $work 'GameLaunchDiff.exe'
    Copy-Item $Exe $copy
    $acl = '*' + $account.SID.Value + ':(OI)(CI)M'
    & icacls.exe $work /grant $acl | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'Cannot grant test directory access to temporary test user' }
    $credential = [pscredential]::new(("$env:COMPUTERNAME\" + $name), $secret)
    $child = Start-Process -FilePath $copy -ArgumentList @('capture','snapshot.json') -WorkingDirectory $work -Credential $credential -Wait -PassThru -RedirectStandardOutput (Join-Path $work 'stdout.txt') -RedirectStandardError (Join-Path $work 'stderr.txt')
    if ($child.ExitCode -ne 0) {
        if (Test-Path (Join-Path $work 'stderr.txt')) { Get-Content (Join-Path $work 'stderr.txt') | Write-Host }
        throw "Standard-user capture failed: $($child.ExitCode)"
    }
    $snapshot = Get-Content (Join-Path $work 'snapshot.json') -Raw | ConvertFrom-Json
    if ($snapshot.elevated -ne $false -or $null -eq $snapshot.elevated) { throw 'Expected a non-elevated capture token' }
    if (-not $snapshot.processes_complete -or $snapshot.processes.Count -eq 0) { throw 'Standard-user process inventory unavailable' }
    if (-not $snapshot.services_complete -or -not $snapshot.drivers_complete) {
        if ($snapshot.warnings.Count -eq 0) { throw 'Missing warning for partial inventory' }
    }
    Write-Host "Standard-user capture passed (non-elevated, processes=$($snapshot.processes.Count), services=$($snapshot.services.Count), drivers=$($snapshot.drivers.Count))"
    $child.Dispose()
} finally {
    if ($null -ne $account) { Remove-LocalUser -SID $account.SID -ErrorAction Stop }
    if (Test-Path $work) { Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction Stop }
}
$global:LASTEXITCODE = 0
