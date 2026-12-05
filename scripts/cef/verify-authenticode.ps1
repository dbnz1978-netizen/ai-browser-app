[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidateNotNullOrEmpty()]
    [string]$Path,

    [string]$ExpectedThumbprint,

    [switch]$RequireTimestamp
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

if (-not (Test-Path -LiteralPath $Path -PathType Container)) {
    throw "CEF runtime directory does not exist: $Path"
}

$root = (Resolve-Path -LiteralPath $Path).Path
$peFiles = @(
    Get-ChildItem -LiteralPath $root -File -Recurse |
        Where-Object { $_.Extension -in @(".exe", ".dll") } |
        Sort-Object FullName
)

if ($peFiles.Count -eq 0) {
    throw "No EXE or DLL files were found in the CEF runtime directory: $root"
}

$exeCount = @($peFiles | Where-Object { $_.Extension -eq ".exe" }).Count
$dllCount = @($peFiles | Where-Object { $_.Extension -eq ".dll" }).Count
if ($exeCount -eq 0 -or $dllCount -eq 0) {
    throw "The CEF runtime must contain at least one EXE and one DLL (found EXE=$exeCount, DLL=$dllCount)."
}

$normalizedThumbprint = $null
if (-not [string]::IsNullOrWhiteSpace($ExpectedThumbprint)) {
    $normalizedThumbprint = ($ExpectedThumbprint -replace "\s", "").ToUpperInvariant()
    if ($normalizedThumbprint -notmatch "^[A-F0-9]{40}$") {
        throw "ExpectedThumbprint must be a 40-character SHA-1 certificate thumbprint."
    }
}

$programFilesX86 = [Environment]::GetEnvironmentVariable("ProgramFiles(x86)")
if ([string]::IsNullOrWhiteSpace($programFilesX86)) {
    throw "The Windows x86 Program Files directory could not be resolved."
}

$sdkBin = Join-Path $programFilesX86 "Windows Kits\10\bin"
if (-not (Test-Path -LiteralPath $sdkBin -PathType Container)) {
    throw "Windows SDK SignTool directory was not found: $sdkBin"
}

$signTool = Get-ChildItem -LiteralPath $sdkBin -Filter "signtool.exe" -File -Recurse |
    Where-Object { $_.FullName -match "\\x64\\signtool\.exe$" } |
    Sort-Object FullName -Descending |
    Select-Object -First 1

if (-not $signTool) {
    throw "A 64-bit Windows SDK SignTool executable was not found under: $sdkBin"
}

Write-Host "[CEF-SIGNATURE] Runtime root: $root"
Write-Host "[CEF-SIGNATURE] SignTool: $($signTool.FullName)"
Write-Host "[CEF-SIGNATURE] Files to verify: $($peFiles.Count) (EXE=$exeCount, DLL=$dllCount)"
if ($RequireTimestamp) {
    Write-Host "[CEF-SIGNATURE] RFC 3161 timestamp is required."
}

$verified = 0
foreach ($file in $peFiles) {
    $signature = Get-AuthenticodeSignature -LiteralPath $file.FullName

    if ($signature.Status -ne [System.Management.Automation.SignatureStatus]::Valid) {
        throw "Authenticode status for '$($file.FullName)' is '$($signature.Status)': $($signature.StatusMessage)"
    }

    if (-not $signature.SignerCertificate) {
        throw "A valid Authenticode signature has no signer certificate: $($file.FullName)"
    }

    if ($normalizedThumbprint -and
        $signature.SignerCertificate.Thumbprint.ToUpperInvariant() -ne $normalizedThumbprint) {
        throw "Unexpected signing certificate for '$($file.FullName)': $($signature.SignerCertificate.Thumbprint)"
    }

    if ($RequireTimestamp -and -not $signature.TimeStamperCertificate) {
        throw "The Authenticode signature has no RFC 3161 timestamp: $($file.FullName)"
    }

    $toolOutput = & $signTool.FullName verify /pa /all /v $file.FullName 2>&1
    $toolExitCode = $LASTEXITCODE
    if ($toolExitCode -ne 0) {
        $details = ($toolOutput | Out-String).Trim()
        throw "SignTool verification failed for '$($file.FullName)' (exit $toolExitCode). $details"
    }

    $signerSubject = $signature.SignerCertificate.Subject
    Write-Host "[CEF-SIGNATURE] VALID $($file.Name) signer='$signerSubject' timestamp=$([bool]$signature.TimeStamperCertificate)"
    $verified++
}

if ($verified -ne $peFiles.Count) {
    throw "Only $verified of $($peFiles.Count) CEF executable files passed signature verification."
}

Write-Host "[CEF-SIGNATURE] SUCCESS: all $verified EXE/DLL files passed Authenticode and SignTool verification."
