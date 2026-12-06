[CmdletBinding()]
param(
    [string]$PackagePath = $PSScriptRoot,
    [switch]$InstallCurrentUserTrust
)

$ErrorActionPreference = "Stop"
$expectedSubject = "CN=AI Browser Local CEF Preview"
$codeSigningOid = "1.3.6.1.5.5.7.3.3"

if (-not $InstallCurrentUserTrust) {
    throw "Ничего не изменено. Для локального теста явно запустите: .\Prepare-CefLocalPreview.ps1 -InstallCurrentUserTrust. Будет изменено только хранилище сертификатов текущего пользователя Windows."
}

$resolvedPackagePath = (Resolve-Path -LiteralPath $PackagePath).Path
$requiredNames = @("cefsimple.exe", "cefsimple.dll", "chrome_elf.dll", "libcef.dll", "icudtl.dat", "resources.pak", "locales")
foreach ($name in $requiredNames) {
    $candidate = Join-Path $resolvedPackagePath $name
    if (-not (Test-Path -LiteralPath $candidate)) {
        throw "В каталоге сборки отсутствует обязательный файл: $name"
    }
}

$subjectCertificates = @(
    foreach ($candidate in Get-ChildItem -Path Cert:\CurrentUser\My) {
        if ($candidate.Subject -ne $expectedSubject -or
            -not $candidate.HasPrivateKey -or
            $candidate.NotAfter -le (Get-Date)) {
            continue
        }
        $ekuExtension = $candidate.Extensions |
            Where-Object { $_.Oid.Value -eq "2.5.29.37" } |
            Select-Object -First 1
        if (-not $ekuExtension) { continue }
        $eku = [System.Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension]::new($ekuExtension, $false)
        if ($eku.EnhancedKeyUsages | Where-Object { $_.Value -eq $codeSigningOid }) {
            $candidate
        }
    }
) | Sort-Object NotAfter -Descending

if ($subjectCertificates.Count -gt 0) {
    $certificate = $subjectCertificates[0]
    Write-Host "[CEF-LOCAL-SIGN] Reusing current-user development certificate: $($certificate.Thumbprint)"
} else {
    Write-Host "[CEF-LOCAL-SIGN] Creating a local-only RSA code-signing certificate."
    $certificate = New-SelfSignedCertificate -Subject $expectedSubject -Type CodeSigningCert -CertStoreLocation "Cert:\CurrentUser\My" -KeyAlgorithm RSA -KeyLength 3072 -HashAlgorithm SHA256 -KeyExportPolicy NonExportable -NotAfter (Get-Date).AddYears(2)
    if (-not $certificate -or -not $certificate.HasPrivateKey) {
        throw "Не удалось создать локальный сертификат подписи."
    }
}

$certificateFile = Join-Path $resolvedPackagePath "AI-Browser-Local-Preview.cer"
$trustStoresAdded = [System.Collections.Generic.List[string]]::new()
$createdCertificate = ($subjectCertificates.Count -eq 0)

try {
    Export-Certificate -Cert $certificate -FilePath $certificateFile -Force | Out-Null
    if (-not (Test-Path -LiteralPath $certificateFile -PathType Leaf)) {
        throw "Не удалось экспортировать открытый сертификат."
    }

    $certUtil = Join-Path $env:WINDIR "System32\certutil.exe"
    if (-not (Test-Path -LiteralPath $certUtil -PathType Leaf)) {
        throw "Не найден certutil.exe."
    }

    # Use the .NET X509Store API directly. Launching certutil.exe from a
    # non-interactive Windows runner can stall while updating a user trust
    # store; the in-process API avoids the external process and its prompt/
    # timeout behavior. Only CurrentUser stores are touched.
    $publicTrustCertificate = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new($certificateFile)
    try {
        foreach ($storeName in @("Root", "TrustedPublisher")) {
            $store = [System.Security.Cryptography.X509Certificates.X509Store]::new(
                $storeName,
                [System.Security.Cryptography.X509Certificates.StoreLocation]::CurrentUser
            )
            try {
                $store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadWrite)
                $alreadyTrusted = $false
                foreach ($storedCertificate in $store.Certificates) {
                    if ($storedCertificate.Thumbprint -eq $certificate.Thumbprint) {
                        $alreadyTrusted = $true
                        break
                    }
                }

                if (-not $alreadyTrusted) {
                    Write-Host "[CEF-LOCAL-SIGN] Adding certificate to CurrentUser\$storeName (not LocalMachine)."
                    $store.Add($publicTrustCertificate)
                    $trustStoresAdded.Add($storeName)
                }

                $verifiedTrust = $false
                foreach ($storedCertificate in $store.Certificates) {
                    if ($storedCertificate.Thumbprint -eq $certificate.Thumbprint) {
                        $verifiedTrust = $true
                        break
                    }
                }
                if (-not $verifiedTrust) {
                    throw "Сертификат не найден после добавления в CurrentUser\${storeName}."
                }
                Write-Host "[CEF-LOCAL-SIGN] Verified CurrentUser\$storeName certificate trust."
            } finally {
                $store.Dispose()
            }
        }
    } finally {
        $publicTrustCertificate.Dispose()
    }

    $requiredSignedNames = @("cefsimple.exe", "chrome_elf.dll", "cefsimple.dll")
    $binaryFiles = @(
        Get-ChildItem -LiteralPath $resolvedPackagePath -File -Recurse |
            Where-Object { $_.Extension -in @(".exe", ".dll") } |
            Sort-Object FullName
    )
    if ($binaryFiles.Count -eq 0) {
        throw "В пакете не найдено исполняемых файлов EXE/DLL."
    }

    foreach ($file in $binaryFiles) {
        $signature = Get-AuthenticodeSignature -LiteralPath $file.FullName
        $isRequiredPair = $requiredSignedNames -contains $file.Name.ToLowerInvariant()

        if ($isRequiredPair) {
            if ($signature.Status -notin @("NotSigned", "Valid")) {
                throw "Недействительная или недоверенная подпись обязательного bootstrap-файла $($file.Name): $($signature.Status). Файл не изменён."
            }
            # The Windows bootstrap requires the bootstrap EXE, chrome_elf.dll
            # and client DLL to use one signer. Apply our local development
            # certificate to this exact trio for the personal preview package.
            Write-Host "[CEF-LOCAL-SIGN] Applying the same local preview signer to required bootstrap file: $($file.Name)"
            $signed = Set-AuthenticodeSignature -LiteralPath $file.FullName -Certificate $certificate -HashAlgorithm SHA256
            if ($signed.Status -ne "Valid" -or -not $signed.SignerCertificate -or
                $signed.SignerCertificate.Thumbprint -ne $certificate.Thumbprint) {
                throw "Не удалось подписать $($file.FullName) единым локальным сертификатом: $($signed.Status) $($signed.StatusMessage)"
            }
        } elseif ($signature.Status -eq "NotSigned") {
            Write-Host "[CEF-LOCAL-SIGN] Signing unsigned runtime file $($file.Name)"
            $signed = Set-AuthenticodeSignature -LiteralPath $file.FullName -Certificate $certificate -HashAlgorithm SHA256
            if ($signed.Status -ne "Valid") {
                throw "Не удалось подписать $($file.FullName): $($signed.Status) $($signed.StatusMessage)"
            }
        } elseif ($signature.Status -eq "Valid") {
            Write-Host "[CEF-LOCAL-SIGN] Preserving valid existing signature: $($file.Name)"
        } else {
            throw "Недействительная или недоверенная подпись $($file.Name): $($signature.Status). Файл не изменён."
        }
    }

    foreach ($name in $requiredSignedNames) {
        $filePath = Join-Path $resolvedPackagePath $name
        $signature = Get-AuthenticodeSignature -LiteralPath $filePath
        if ($signature.Status -ne "Valid" -or
            -not $signature.SignerCertificate -or
            $signature.SignerCertificate.Thumbprint -ne $certificate.Thumbprint) {
            throw "Bootstrap, chrome_elf.dll и клиентская DLL должны быть подписаны одним локальным сертификатом. Проверка не пройдена: $name"
        }
    }

    foreach ($file in $binaryFiles) {
        $signature = Get-AuthenticodeSignature -LiteralPath $file.FullName
        if ($signature.Status -ne "Valid") {
            throw "Проверка Authenticode не пройдена для $($file.Name): $($signature.Status)"
        }
    }

    $signtool = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($signtool) {
        foreach ($file in $binaryFiles) {
            & $signtool.Source verify /pa /all /v $file.FullName
            if ($LASTEXITCODE -ne 0) {
                throw "SignTool не подтвердил подпись: $($file.FullName)"
            }
        }
    } else {
        Write-Warning "SignTool не найден. Проверка выполнена через Get-AuthenticodeSignature; для локальной проверки это допустимо."
    }
} catch {
    $failure = $_
    Write-Warning "Подготовка CEF Preview завершилась ошибкой. Удаляю только доверие, добавленное этим запуском."

    foreach ($storeName in ($trustStoresAdded | Select-Object -Unique)) {
        $store = $null
        try {
            $store = [System.Security.Cryptography.X509Certificates.X509Store]::new(
                $storeName,
                [System.Security.Cryptography.X509Certificates.StoreLocation]::CurrentUser
            )
            $store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadWrite)
            $storedCertificates = @(
                foreach ($storedCertificate in $store.Certificates) {
                    if ($storedCertificate.Thumbprint -eq $certificate.Thumbprint) {
                        $storedCertificate
                    }
                }
            )
            foreach ($storedCertificate in $storedCertificates) {
                $store.Remove($storedCertificate)
            }
        } catch {
            Write-Warning "Не удалось автоматически откатить доверие в CurrentUser\${storeName}: $($_.Exception.Message)"
        } finally {
            if ($store) { $store.Dispose() }
        }
    }

    if ($createdCertificate -and $certificate) {
        try {
            $createdCertificateEntry = Get-ChildItem -Path "Cert:\CurrentUser\My" |
                Where-Object { $_.Thumbprint -eq $certificate.Thumbprint } |
                Select-Object -First 1
            if ($createdCertificateEntry) {
                Remove-Item -LiteralPath $createdCertificateEntry.PSPath -Force -ErrorAction Stop
                Write-Host "[CEF-LOCAL-SIGN] Removed the certificate created by this failed run."
            }
        } catch {
            Write-Warning "Не удалось удалить новый сертификат из CurrentUser\My: $($_.Exception.Message)"
        }
    }

    if (Test-Path -LiteralPath $certificateFile -PathType Leaf) {
        Remove-Item -LiteralPath $certificateFile -Force -ErrorAction SilentlyContinue
    }
    throw $failure
}

Write-Host ""
Write-Host "[CEF-LOCAL-SIGN] ГОТОВО"
Write-Host "Отпечаток: $($certificate.Thumbprint)"
Write-Host "Открытый сертификат: $certificateFile"
Write-Host "Доверие добавлено только в CurrentUser\Root и CurrentUser\TrustedPublisher."
Write-Host "Закрытый ключ не экспортировался и не помещался в пакет."
Write-Warning "Это локальная подпись для личного тестирования. Она не является публично доверенной подписью издателя и не устраняет предупреждения SmartScreen для других пользователей."
