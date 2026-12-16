<#
.SYNOPSIS
    Registers the Danji Cam virtual camera source for development (M4.5). Run elevated.

.DESCRIPTION
    The Windows Frame Server only loads machine-wide (HKLM) COM registrations, so
    danjicam_vcam.dll must be registered by an administrator. This script:
      1. removes the P3/P4 prototype camera and its registration, if present;
      2. copies danjicam_vcam.dll to C:\ProgramData\DanjiCam\vcam (the Frame Server keeps
         the DLL loaded, so the build output itself must not be registered), stopping the
         Frame Server services first if an older copy is in use;
      3. registers it (regsvr32).
    Then start Danji Cam once: it creates the "Danji Cam" camera (System lifetime), which
    stays listed afterwards. The installer replaces this in M6 (Q-09).

    -Remove unlists the camera, unregisters the DLL and deletes the copy.
    Stopping the Frame Server closes every open camera in apps that use one.

.EXAMPLE
    pwsh -File tools\vcam\register.ps1                      # newest Release (else Debug) build
    pwsh -File tools\vcam\register.ps1 -Preset windows-msvc-debug
    pwsh -File tools\vcam\register.ps1 -Remove
#>
#Requires -RunAsAdministrator
param(
    [string] $Preset,
    [switch] $Remove
)
$ErrorActionPreference = 'Stop'

$root      = Resolve-Path (Join-Path $PSScriptRoot '..\..')
$installed = Join-Path $env:ProgramData 'DanjiCam\vcam'
$ourClsid  = '{C08FF463-D140-4C9F-AD8D-B5872F05A6BB}'
$protoClsid = '{2CEAB0D0-90EB-406B-AEF9-68A04E59F518}'

function Find-Build([string] $file) {
    $presets = if ($Preset) { @($Preset) } else { @('windows-msvc-release', 'windows-msvc-debug') }
    foreach ($p in $presets) {
        $candidate = Get-ChildItem -Path (Join-Path $root "out\build\$p") -Recurse -Filter $file -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($candidate) { return $candidate.FullName }
    }
    throw "$file not found: build the $($presets -join ' or ') preset first."
}

function Get-RegisteredPath([string] $clsid) {
    $key = "HKLM:\Software\Classes\CLSID\$clsid\InprocServer32"
    if (Test-Path $key) { return (Get-ItemProperty $key).'(default)' }
    return $null
}

function Stop-FrameServer {
    foreach ($name in 'FrameServerMonitor', 'FrameServer') {
        $svc = Get-Service -Name $name -ErrorAction SilentlyContinue
        if ($svc -and $svc.Status -ne 'Stopped') {
            Write-Host "Stopping $name (open cameras close)"
            Stop-Service -Name $name -Force
        }
    }
}

function Invoke-Regsvr([string] $dll, [switch] $Unregister) {
    $regArgs = @('/s') + $(if ($Unregister) { @('/u') } else { @() }) + @("`"$dll`"")
    $p = Start-Process -FilePath "$env:SystemRoot\System32\regsvr32.exe" -ArgumentList $regArgs -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "regsvr32 $($regArgs -join ' ') failed with exit code $($p.ExitCode)" }
}

$tool = Find-Build 'danji_vcam_tool.exe'

# 1. The prototype camera (P3/P4) would be listed under the same name.
$proto = Get-RegisteredPath $protoClsid
if ($proto) {
    Write-Host "Removing the P3/P4 prototype camera ($proto)"
    & $tool remove --clsid $protoClsid | Write-Host
    Stop-FrameServer
    if (Test-Path $proto) { Invoke-Regsvr $proto -Unregister }
    Remove-Item "HKLM:\Software\Classes\CLSID\$protoClsid" -Recurse -ErrorAction SilentlyContinue
}

$target = Join-Path $installed 'danjicam_vcam.dll'
if ($Remove) {
    & $tool remove | Write-Host
    Stop-FrameServer
    if (Test-Path $target) { Invoke-Regsvr $target -Unregister }
    Remove-Item $installed -Recurse -Force -ErrorAction SilentlyContinue
    Write-Host 'Danji Cam virtual camera removed.'
    return
}

# 2-3. Install the current build.
$dll = Find-Build 'danjicam_vcam.dll'
New-Item -ItemType Directory -Force -Path $installed | Out-Null
if ((Test-Path $target) -and ((Get-FileHash $target).Hash -ne (Get-FileHash $dll).Hash)) { Stop-FrameServer }
Copy-Item $dll $target -Force
Invoke-Regsvr $target
Write-Host "Registered $target ($ourClsid)"
& $tool status | Write-Host
Write-Host 'Start Danji Cam: it lists the "Danji Cam" camera; then pick it in Discord (Voice & Video).'
