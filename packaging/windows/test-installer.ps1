# Installs AURORA silently into a temporary folder, runs the installed
# AURORA.exe --smoke-test, uninstalls it and checks that nothing is left.
# Used by CI (.github/workflows/windows.yml); can be run by hand too.
# SPDX-License-Identifier: AGPL-3.0-only
#
# Usage: pwsh packaging/windows/test-installer.ps1 -Setup <AURORA-Setup-x.y.z-x64.exe>

param(
    [Parameter(Mandatory = $true)] [string] $Setup,
    [string] $InstallDir = (Join-Path ([System.IO.Path]::GetTempPath()) "AURORA-installer-test"),
    # More files the installer must put next to AURORA.exe (CI: aurora-mcp.exe).
    [string[]] $ExtraFiles = @()
)

$ErrorActionPreference = "Stop"

function Wait-Exit([System.Diagnostics.Process] $process, [int] $seconds, [string] $what) {
    if (-not $process.WaitForExit($seconds * 1000)) {
        Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
        throw "$what timed out after $seconds s"
    }
    return $process.ExitCode
}

$Setup = (Resolve-Path $Setup).Path
if (Test-Path $InstallDir) { throw "Install folder already exists: $InstallDir (remove it first)" }

$logDir = Split-Path $InstallDir -Parent
$shortcut = Join-Path ([Environment]::GetFolderPath("Programs")) "AURORA.lnk"
$exe = Join-Path $InstallDir "AURORA.exe"

# 1. Silent install for the current user (no admin rights needed).
Write-Host "Installing $Setup into $InstallDir"
$p = Start-Process -FilePath $Setup -PassThru -ArgumentList @(
    "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/CURRENTUSER",
    "/DIR=`"$InstallDir`"", "/LOG=`"$(Join-Path $logDir 'aurora-install.log')`"")
$null = $p.Handle
$code = Wait-Exit $p 300 "Install"
if ($code -ne 0) { throw "Installer exited with code $code (log: $logDir\aurora-install.log)" }

foreach ($file in @("AURORA.exe", "LICENSE.txt", "THIRD_PARTY_LICENSES.md", "SOURCE.txt", "unins000.exe") + $ExtraFiles) {
    if (-not (Test-Path (Join-Path $InstallDir $file))) { throw "Installed file missing: $file" }
}
if (-not (Test-Path $shortcut)) { throw "Start menu shortcut missing: $shortcut" }
Write-Host "Installed files and Start menu shortcut are present"

# 2. The installed copy starts, runs the smoke test and exits cleanly.
$p = Start-Process -FilePath $exe -ArgumentList "--smoke-test" -PassThru
$null = $p.Handle
$code = Wait-Exit $p 120 "Smoke test of the installed AURORA.exe"
if ($code -ne 0) { throw "Installed AURORA.exe smoke test failed with exit code $code" }
Write-Host "Installed AURORA.exe smoke test passed"

# 3. Silent uninstall. unins000.exe hands over to a temporary copy of itself
#    and exits at once, so wait until the files are really gone.
$p = Start-Process -FilePath (Join-Path $InstallDir "unins000.exe") -PassThru -ArgumentList @(
    "/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/LOG=`"$(Join-Path $logDir 'aurora-uninstall.log')`"")
$null = $p.Handle
$code = Wait-Exit $p 120 "Uninstall"
if ($code -ne 0) { throw "Uninstaller exited with code $code" }

$deadline = (Get-Date).AddSeconds(120)
$mcp = Join-Path $InstallDir "aurora-mcp.exe"
while ((Test-Path $exe) -or (Test-Path $mcp) -or (Test-Path $shortcut)) {
    if ((Get-Date) -gt $deadline) { throw "Uninstall left files behind (AURORA.exe, aurora-mcp.exe or Start menu shortcut)" }
    Start-Sleep -Milliseconds 500
}
Write-Host "Uninstall removed AURORA.exe and the Start menu shortcut"
Write-Host "Installer test PASSED"
