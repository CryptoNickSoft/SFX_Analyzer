$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$src = Join-Path $root 'src'
$out = Join-Path $root 'build'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Path $out | Out-Null

$enc1251 = [System.Text.Encoding]::GetEncoding(1251)
Get-ChildItem $src -File | ForEach-Object {
    $text = [System.IO.File]::ReadAllText($_.FullName, [System.Text.Encoding]::UTF8)
    $text = $text.Replace("`r`n", "`n").Replace("`n", "`r`n")
    [System.IO.File]::WriteAllText((Join-Path $out $_.Name), $text, $enc1251)
    "converted: " + $_.Name
}

$hhc = 'C:\Program Files (x86)\HTML Help Workshop\hhc.exe'
if (-not (Test-Path $hhc)) { throw "hhc.exe not found: $hhc" }
Push-Location $out
try {
    & $hhc (Join-Path $out 'help.hhp')
    "hhc exit=$LASTEXITCODE"
} finally {
    Pop-Location
}
Get-ChildItem $out -Filter *.chm | ForEach-Object { "chm: " + $_.Name + " " + $_.Length + " bytes" }
