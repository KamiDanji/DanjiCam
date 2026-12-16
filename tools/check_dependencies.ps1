<#
.SYNOPSIS
    Enforces the subsystem dependency rule (ARCHITECTURE §3, ADR-0008) on #include lines.
.DESCRIPTION
    - include/danji/<sub>/** and src/<sub>/** may include only <danji/X/...> headers
      for X in the allowed set of <sub> (or <sub> itself).
    - Qt headers are allowed only in src/ui and apps/.
    - include/danji/core/** stays free of Windows and GPU headers.
    - A subsystem directory missing from the rule table is itself a violation, so
      adding a subsystem forces an explicit decision here and in ARCHITECTURE §3.
    Mirrors the DEPS lists in src/CMakeLists.txt. Exits 1 on any violation.
#>
param(
    [Parameter(Mandatory)] [string] $Root
)
$ErrorActionPreference = 'Stop'

$engine = @('core', 'gpu', 'capture', 'tracking', 'gesture', 'vfx', 'compositor', 'output', 'vcam')
$allowed = @{
    core       = @()
    gpu        = @('core')
    capture    = @('core', 'gpu')
    tracking   = @('core', 'gpu')
    gesture    = @('core', 'gpu', 'tracking')
    vfx        = @('core', 'gpu', 'tracking')
    compositor = @('core', 'gpu', 'tracking', 'vfx')
    output     = @('core', 'gpu', 'vcam')       # never compositor: Clean path independence (§7.2); vcam: transport writer (M4.3)
    vcam       = @('core')                       # transport protocol only
    app        = $engine
    ui         = $engine + @('app')
}
$qtAllowed = @('ui')
$extensions = @('.h', '.hpp', '.cpp', '.cxx', '.ixx', '.inl')

$danjiInclude = [regex]'^\s*#\s*include\s*[<"]danji/([A-Za-z0-9_]+)/'
$qtInclude    = [regex]'^\s*#\s*include\s*[<"](Q[A-Z]\w*|Qt\w*/)'
$platformInclude = [regex]'^\s*#\s*include\s*[<"](windows\.h|d3d|dxgi|wrl/|mf|winrt/)'

$violations = 0
function Report([string] $path, [int] $line, [string] $message) {
    Write-Host ("{0}:{1}: {2}" -f $path, $line, $message)
    $script:violations++
}

function Test-Tree([string] $dir, [string] $subsystem, [bool] $isCorePublic) {
    $files = Get-ChildItem -Path $dir -Recurse -File | Where-Object { $extensions -contains $_.Extension }
    foreach ($file in $files) {
        $lineNo = 0
        foreach ($line in [System.IO.File]::ReadLines($file.FullName)) {
            $lineNo++
            $m = $danjiInclude.Match($line)
            if ($m.Success) {
                $target = $m.Groups[1].Value
                if ($subsystem -ne '*' -and $target -ne $subsystem -and $allowed[$subsystem] -notcontains $target) {
                    Report $file.FullName $lineNo "'$subsystem' must not depend on '$target' (ARCHITECTURE §3)"
                }
            }
            if ($qtInclude.IsMatch($line) -and $subsystem -ne '*' -and $qtAllowed -notcontains $subsystem) {
                Report $file.FullName $lineNo "Qt header in engine subsystem '$subsystem' (ADR-0008)"
            }
            if ($isCorePublic -and $platformInclude.IsMatch($line)) {
                Report $file.FullName $lineNo "core public headers must stay free of Windows/GPU headers"
            }
        }
    }
}

foreach ($kind in @('include/danji', 'src')) {
    $base = Join-Path $Root $kind
    if (-not (Test-Path $base)) { continue }
    foreach ($dir in Get-ChildItem -Path $base -Directory) {
        $name = $dir.Name
        if (-not $allowed.ContainsKey($name)) {
            Report $dir.FullName 0 "unknown subsystem '$name': add it to tools/check_dependencies.ps1 and ARCHITECTURE §3"
            continue
        }
        Test-Tree $dir.FullName $name ($kind -eq 'include/danji' -and $name -eq 'core')
    }
}

if ($violations -gt 0) {
    Write-Host "check_dependencies: $violations violation(s)."
    exit 1
}
Write-Host "check_dependencies: OK."
exit 0
