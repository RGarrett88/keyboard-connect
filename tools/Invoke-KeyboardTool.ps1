function Invoke-KeyboardTool {
    param([string]$File, [string[]]$Arguments)
    Get-Command -Name $File -CommandType Application -ErrorAction Stop | Out-Null
    $taskExit = 1
    # Windows PowerShell turns redirected native stderr into ErrorRecords,
    # including harmless compiler warnings. Fail on the exit code instead.
    $taskSavedPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        & $File @Arguments 2>&1 | ForEach-Object { $_.ToString() }
        $taskExit = $LASTEXITCODE
    } finally { $ErrorActionPreference = $taskSavedPreference }
    if ($taskExit -ne 0) { throw "$File failed with exit code $taskExit" }
}
