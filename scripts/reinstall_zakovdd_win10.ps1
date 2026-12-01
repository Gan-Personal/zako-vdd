<#
.SYNOPSIS
    Reinstall the Win10-adapted ZakoVDD (15.1.x) driver after a Sunshine update.
.DESCRIPTION
    1. Ensures the local test-signing certificate is trusted (Root & TrustedPublisher).
    2. Removes all existing ZakoVDD OEM driver packages (including any 99.x/100.x/15.0.x
       package that Sunshine may have installed, which would otherwise outrank 15.1.x).
    3. Installs the Win10-adapted 15.1.x driver package via pnputil.
    4. Syncs the driver files into C:\Program Files\Sunshine\tools\vdd\.
    5. Restarts the ZakoVDD display adapter device and verifies the active version.
#>
[CmdletBinding()]
param(
    [string]$DriverDir,
    [string]$SunshineVddDir = 'C:\Program Files\Sunshine\tools\vdd'
)

$ErrorActionPreference = 'Stop'

# Self-elevate if not running as Administrator
$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator
)
if (-not $isAdmin) {
    $argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"")
    if ($DriverDir) { $argList += @('-DriverDir', "`"$DriverDir`"") }
    if ($SunshineVddDir) { $argList += @('-SunshineVddDir', "`"$SunshineVddDir`"") }
    Start-Process -FilePath 'powershell.exe' -ArgumentList $argList -Verb RunAs -Wait
    exit $LASTEXITCODE
}

$repoRoot = Split-Path -Parent $PSScriptRoot
if (-not $DriverDir) {
    $DriverDir = Join-Path $repoRoot 'dist\ZakoVDD_15_1\x64\Release\ZakoVDD'
}

$infPath = Join-Path $DriverDir 'ZakoVDD.inf'
$dllPath = Join-Path $DriverDir 'ZakoVDD.dll'
$catPath = Join-Path $DriverDir 'zakovdd.cat'
$cerPath = Join-Path (Split-Path -Parent $DriverDir) 'ZakoVDD.cer'
if (-not (Test-Path $cerPath)) {
    $cerPath = Join-Path $DriverDir 'ZakoVDD.cer'
}

if (-not (Test-Path $infPath)) {
    throw "ZakoVDD.inf not found at: $infPath`nExtract Built-Driver-Release-x64.zip into dist\ZakoVDD_15_1\ or pass -DriverDir."
}

Write-Host "=== 1. Checking driver package ===" -ForegroundColor Cyan
Select-String -Path $infPath -Pattern 'DriverVer' | ForEach-Object { Write-Host $_.Line }

if (Test-Path $cerPath) {
    Write-Host "`n=== 2. Ensuring signing certificate is trusted ===" -ForegroundColor Cyan
    $cert = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2($cerPath)
    foreach ($storeName in @('Root', 'TrustedPublisher')) {
        $existing = Get-ChildItem "Cert:\LocalMachine\$storeName" | Where-Object { $_.Thumbprint -eq $cert.Thumbprint }
        if (-not $existing) {
            Import-Certificate -FilePath $cerPath -CertStoreLocation "Cert:\LocalMachine\$storeName" | Out-Null
            Write-Host "Imported certificate into Cert:\LocalMachine\$storeName ($($cert.Thumbprint))"
        } else {
            Write-Host "Certificate already trusted in Cert:\LocalMachine\$storeName"
        }
    }
}

Write-Host "`n=== 3. Removing old ZakoVDD OEM packages ===" -ForegroundColor Cyan
$oldDrivers = Get-WindowsDriver -Online | Where-Object { $_.OriginalFileName -match 'zakovdd\.inf$' }
foreach ($d in $oldDrivers) {
    Write-Host "Deleting $($d.Driver) (Version $($d.Version))..."
    & pnputil.exe /delete-driver $d.Driver /uninstall /force
}

Write-Host "`n=== 4. Installing Win10-adapted ZakoVDD driver ===" -ForegroundColor Cyan
& pnputil.exe /add-driver $infPath /install
if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne 259 -and $LASTEXITCODE -ne 3010) {
    throw "pnputil /add-driver failed with exit code $LASTEXITCODE"
}

if (Test-Path $SunshineVddDir) {
    Write-Host "`n=== 5. Syncing driver files to $SunshineVddDir ===" -ForegroundColor Cyan
    Copy-Item -Path $dllPath -Destination $SunshineVddDir -Force
    Copy-Item -Path $infPath -Destination $SunshineVddDir -Force
    if (Test-Path $catPath) { Copy-Item -Path $catPath -Destination $SunshineVddDir -Force }
    if (Test-Path $cerPath) { Copy-Item -Path $cerPath -Destination $SunshineVddDir -Force }
    Write-Host "Synced successfully."
}

Write-Host "`n=== 6. Restarting Zako Display Adapter and verifying ===" -ForegroundColor Cyan
$devices = Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | Where-Object {
    $_.FriendlyName -match 'Zako' -or $_.InstanceId -match 'ZAKOVDD'
}
foreach ($dev in $devices) {
    Write-Host "Restarting $($dev.InstanceId)..."
    Disable-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 1
    Enable-PnpDevice -InstanceId $dev.InstanceId -Confirm:$false -ErrorAction SilentlyContinue
    Start-Sleep -Seconds 2

    $ver = (Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName 'DEVPKEY_Device_DriverVersion').Data
    $inf = (Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName 'DEVPKEY_Device_DriverInfPath').Data
    $st  = (Get-PnpDevice -InstanceId $dev.InstanceId).Status
    Write-Host "Active device: $($dev.InstanceId) | Version=$ver | INF=$inf | Status=$st" -ForegroundColor Green
}

Write-Host "`nDone! ZakoVDD Win10 (15.1.x) is active." -ForegroundColor Green
