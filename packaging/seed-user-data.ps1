# Copies settings and imported reference data from the source folder to the
# folder the packaged Firekeeper.exe uses (%LOCALAPPDATA%\Firekeeper).
# Never overwrites: anything already there is kept.
$src = Split-Path -Parent $PSScriptRoot
$dst = Join-Path $env:LOCALAPPDATA 'Firekeeper'
New-Item -ItemType Directory -Force $dst | Out-Null
if ((Test-Path "$src\settings.json") -and -not (Test-Path "$dst\settings.json")) {
    Copy-Item "$src\settings.json" "$dst\settings.json"
    Write-Host 'Copied settings.json'
}
if (Test-Path "$src\data") {
    Get-ChildItem "$src\data" -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($src.Length + 1)
        $to = Join-Path $dst $rel
        if (-not (Test-Path $to)) {
            New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
            Copy-Item $_.FullName $to
        }
    }
    Write-Host 'Copied data (reference data and vanilla snapshots)'
}
Get-ChildItem $dst | Select-Object Name
