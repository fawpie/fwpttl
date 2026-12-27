param(
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"

$Repo = "fawpie/fwpttl"
$InstallDir = Join-Path $env:LOCALAPPDATA "fwpttl"
$BinPath = Join-Path $InstallDir "fwpttl.exe"

function Remove-FromUserPath {
    param([string]$Dir)
    $current = [Environment]::GetEnvironmentVariable("Path", "User")
    if (-not $current) { return }
    $parts = $current -split ';' | Where-Object { $_ -and ($_.TrimEnd('\') -ine $Dir.TrimEnd('\')) }
    [Environment]::SetEnvironmentVariable("Path", ($parts -join ';'), "User")
}

function Add-ToUserPath {
    param([string]$Dir)
    $current = [Environment]::GetEnvironmentVariable("Path", "User")
    $parts = @()
    if ($current) {
        $parts = $current -split ';' | Where-Object { $_ }
    }
    $exists = $parts | Where-Object { $_.TrimEnd('\') -ieq $Dir.TrimEnd('\') }
    if (-not $exists) {
        $newPath = ($parts + $Dir) -join ';'
        [Environment]::SetEnvironmentVariable("Path", $newPath, "User")
        $env:Path = "$env:Path;$Dir"
    }
}

if ($Uninstall) {
    if (Test-Path $BinPath) {
        try { & $BinPath off | Out-Null } catch {}
    }
    if (Test-Path $InstallDir) {
        Remove-Item -Path $InstallDir -Recurse -Force
    }
    Remove-FromUserPath -Dir $InstallDir
    Write-Host "[fwpttl] Uninstalled successfully."
    exit 0
}

$Url = "https://github.com/$Repo/releases/latest/download/fwpttl-windows-amd64.exe"
New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null

Write-Host "[fwpttl] Downloading fwpttl-windows-amd64.exe..."
Invoke-WebRequest -Uri $Url -OutFile $BinPath -UseBasicParsing

Add-ToUserPath -Dir $InstallDir

Write-Host "[fwpttl] Installed to $BinPath"
Write-Host "[fwpttl] Run 'fwpttl' in a terminal to toggle TTL lock on/off."
Write-Host "[fwpttl] Note: Open a new terminal window if 'fwpttl' is not recognized immediately."
