[CmdletBinding()]
param(
    [string]$CertificatePath = (Join-Path $PSScriptRoot "AI-Browser-Local-Preview.cer"),
    [string]$ExpectedThumbprint
)

$ErrorActionPreference = "Stop"
if (-not (Test-Path -LiteralPath $CertificatePath -PathType Leaf)) {
    throw "Не найден открытый сертификат: $CertificatePath"
}

$certificate = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new((Resolve-Path -LiteralPath $CertificatePath).Path)
$expectedSubject = "CN=AI Browser Local CEF Preview"
$codeSigningOid = "1.3.6.1.5.5.7.3.3"
if ($certificate.Subject -ne $expectedSubject -or $certificate.Issuer -ne $expectedSubject) {
    throw "Сертификат не является ожидаемым самоподписанным сертификатом AI Browser CEF Preview."
}
$ekuExtension = $certificate.Extensions | Where-Object { $_.Oid.Value -eq "2.5.29.37" } | Select-Object -First 1
if (-not $ekuExtension) {
    throw "В сертификате не найдено расширение Enhanced Key Usage."
}
$eku = [System.Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension]::new($ekuExtension, $false)
if (-not ($eku.EnhancedKeyUsages | Where-Object { $_.Value -eq $codeSigningOid })) {
    throw "В сертификате не найдено назначение Code Signing."
}
if ($ExpectedThumbprint -and $certificate.Thumbprint -ne ($ExpectedThumbprint -replace "\s", "").ToUpperInvariant()) {
    throw "Отпечаток сертификата не совпадает с ожидаемым значением."
}

Write-Host "Сертификат: $($certificate.Thumbprint)"
Write-Host "Перед продолжением сравните этот отпечаток с отпечатком, показанным на компьютере, где собран пакет."
$confirmation = Read-Host "Введите полный отпечаток для явного доверия этому сертификату текущим пользователем"
if (($confirmation -replace "\s", "").ToUpperInvariant() -ne $certificate.Thumbprint) {
    throw "Подтверждение отпечатка не совпало. Хранилище сертификатов не изменено."
}

$certUtil = Join-Path $env:WINDIR "System32\certutil.exe"
$certificateFile = (Resolve-Path -LiteralPath $CertificatePath).Path
foreach ($storeName in @("Root", "TrustedPublisher")) {
    & $certUtil -user -addstore -f $storeName $certificateFile
    if ($LASTEXITCODE -ne 0) {
        throw "Не удалось добавить сертификат в CurrentUser\$storeName (код $LASTEXITCODE)."
    }
    $stored = Get-ChildItem -Path "Cert:\CurrentUser\$storeName" |
        Where-Object { $_.Thumbprint -eq $certificate.Thumbprint } |
        Select-Object -First 1
    if (-not $stored) {
        throw "Сертификат не найден в CurrentUser\$storeName после установки."
    }
}

Write-Host "Открытый сертификат добавлен только в хранилища текущего пользователя Windows."
Write-Warning "Это доверие только для локальных испытаний. Удалить его можно через Remove-CefLocalPreviewTrust.ps1."
