[CmdletBinding()]
param(
    [string]$CertificatePath = (Join-Path $PSScriptRoot "AI-Browser-Local-Preview.cer"),
    [switch]$Force
)

$ErrorActionPreference = "Stop"
if (-not (Test-Path -LiteralPath $CertificatePath -PathType Leaf)) {
    throw "Не найден сертификат: $CertificatePath"
}
$certificate = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new((Resolve-Path -LiteralPath $CertificatePath).Path)
if ($certificate.Subject -ne "CN=AI Browser Local CEF Preview" -or
    $certificate.Issuer -ne $certificate.Subject) {
    throw "Отказ: выбранный сертификат не является локальным сертификатом AI Browser CEF Preview."
}

Write-Host "Будет удалено доверие для $($certificate.Thumbprint) только из хранилищ текущего пользователя:"
Write-Host "- Cert:\CurrentUser\Root"
Write-Host "- Cert:\CurrentUser\TrustedPublisher"
Write-Warning "После удаления доверия CEF Preview с этой подписью перестанет запускаться до повторного доверия сертификату."
if (-not $Force) {
    $answer = Read-Host "Введите REMOVE для продолжения"
    if ($answer -cne "REMOVE") {
        Write-Host "Отменено. Изменений нет."
        exit 0
    }
}

$certUtil = Join-Path $env:WINDIR "System32\certutil.exe"
foreach ($storeName in @("Root", "TrustedPublisher")) {
    & $certUtil -user -delstore $storeName $certificate.Thumbprint
    if ($LASTEXITCODE -ne 0) {
        Write-Warning "Не удалось удалить сертификат из CurrentUser\$storeName (код $LASTEXITCODE). Проверьте хранилище вручную."
    } else {
        Write-Host "Удалено доверие из CurrentUser\$storeName."
    }
}

Write-Host "Закрытый ключ в CurrentUser\My намеренно не удалён; этот скрипт отзывает только локальное доверие."
