param(
    [Parameter(Mandatory=$true)][string]$Verifier,
    [Parameter(Mandatory=$true)][string]$Guest
)
$ErrorActionPreference = 'Stop'
$Verifier = (Resolve-Path -LiteralPath $Verifier).Path
$Guest = (Resolve-Path -LiteralPath $Guest).Path
$source = [IO.File]::ReadAllBytes($Guest)
$nt = [BitConverter]::ToInt32($source, 0x3c)
$opt = $nt + 24
$sec = $opt + [BitConverter]::ToUInt16($source, $nt + 20)
$report = Join-Path (Split-Path -Parent $Verifier) 'load_report.txt'
$temp = Join-Path ([IO.Path]::GetTempPath()) ('scarlett-bad-pe-' + [Guid]::NewGuid().ToString('N'))
[void](New-Item -ItemType Directory -Path $temp)
function Check-BadPe([string]$Name, [int]$Offset, [byte[]]$Value, [string]$Expected) {
    $copy = [byte[]]$source.Clone()
    [Array]::Copy($Value, 0, $copy, $Offset, $Value.Length)
    $file = Join-Path $temp ($Name + '.exe')
    [IO.File]::WriteAllBytes($file, $copy)
    & $Verifier $file 10000
    $code = $LASTEXITCODE
    if ($code -ne 1 -or -not (Test-Path -LiteralPath $report)) {
        throw "$Name did not produce a normal verification failure (exit=$code)"
    }
    $result = Get-Content -Raw -LiteralPath $report
    if ($result -notmatch '(?m)^loader=FAIL\r?$' -or $result -notlike "*$Expected*") {
        throw "${Name}: expected loader rejection '$Expected', got '$result'"
    }
}
try {
    Check-BadPe 'section-count' ($nt + 6) ([BitConverter]::GetBytes([uint16]65535)) 'invalid PE optional header or section count'
    Check-BadPe 'header-size' ($opt + 60) ([BitConverter]::GetBytes([uint32]::MaxValue)) 'invalid PE header, entry or section-table bounds'
    Check-BadPe 'entry-rva' ($opt + 16) ([BitConverter]::GetBytes([uint32]::MaxValue)) 'invalid PE header, entry or section-table bounds'
    Check-BadPe 'section-offset' ($sec + 20) ([BitConverter]::GetBytes([uint32]::MaxValue)) 'exceeds file or image bounds'
    Write-Host 'Malformed synthetic PE tests: 4/4 PASS'
} finally {
    Remove-Item -LiteralPath $temp -Recurse -Force
}
