<#
.SYNOPSIS
    Fails if first-party code uses an API banned by ADR-0011 (FR-17, FR-18, FR-19).
.DESCRIPTION
    Danji Cam never injects into, hooks, or overlays other processes, and never
    draws onto the desktop or a game. This check scans include/, src/ and apps/
    under -Root and exits 1 on any match. Run by CTest (label "lint") and CI.
#>
param(
    [Parameter(Mandatory)] [string] $Root
)
$ErrorActionPreference = 'Stop'

$banned = [ordered]@{
    'SetWindowsHookEx'          = 'global hooks (ADR-0011)'
    'SetWinEventHook'           = 'global event hooks (ADR-0011)'
    'CreateRemoteThread'        = 'code injection (FR-18)'
    'NtCreateThreadEx'          = 'code injection (FR-18)'
    'WriteProcessMemory'        = 'code injection (FR-18)'
    'QueueUserAPC'              = 'code injection (FR-18)'
    'AppInit_DLLs'              = 'DLL injection via registry (FR-18)'
    'Image File Execution Options' = 'IFEO hijacking (FR-18)'
    'UpdateLayeredWindow'       = 'overlay windows (FR-19)'
    'WS_EX_LAYERED'             = 'overlay windows (FR-19)'
    'WS_EX_TRANSPARENT'         = 'click-through overlay windows (FR-19)'
    'WS_EX_TOPMOST'             = 'always-on-top overlay windows (FR-19)'
}
$extensions = @('.h', '.hpp', '.cpp', '.cxx', '.ixx', '.inl', '.c')

$dirs = @('include', 'src', 'apps') | ForEach-Object { Join-Path $Root $_ } | Where-Object { Test-Path $_ }
if (-not $dirs) {
    Write-Error "No include/, src/ or apps/ directory under '$Root'"
}

$violations = 0
$files = Get-ChildItem -Path $dirs -Recurse -File | Where-Object { $extensions -contains $_.Extension }
foreach ($file in $files) {
    $lineNo = 0
    foreach ($line in [System.IO.File]::ReadLines($file.FullName)) {
        $lineNo++
        foreach ($api in $banned.Keys) {
            if ($line.Contains($api)) {
                Write-Host ("{0}:{1}: banned API '{2}': {3}" -f $file.FullName, $lineNo, $api, $banned[$api])
                $violations++
            }
        }
    }
}

if ($violations -gt 0) {
    Write-Host "check_banned_apis: $violations violation(s) in $($files.Count) file(s)."
    exit 1
}
Write-Host "check_banned_apis: OK ($($files.Count) files scanned)."
exit 0
