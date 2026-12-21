# Télécharge la distribution binaire de CEF (version figée) dans third_party/cef.
# Usage : .\scripts\fetch-cef.ps1   (depuis la racine du projet)
#
# SECURITY: la version et l'empreinte sont figées ici. Pour mettre CEF à jour,
# changer ces deux valeurs à partir de https://cef-builds.spotifycdn.com/index.json
# (champ "sha1" du fichier "windows64_minimal"), puis relire le changelog CEF.

$ErrorActionPreference = 'Stop'

$CefVersion = '158.0.7+g8900448+chromium-158.0.8127.108'
$CefSha1    = '2b5634cb982bdac9463a161e009240fcb2601726'
$CefName    = "cef_binary_${CefVersion}_windows64_minimal"
$Archive    = "$CefName.tar.bz2"
$Url        = 'https://cef-builds.spotifycdn.com/' + [uri]::EscapeDataString($Archive)

$Root        = Split-Path -Parent $PSScriptRoot
$ThirdParty  = Join-Path $Root 'third_party'
$Target      = Join-Path $ThirdParty 'cef'
$DownloadDir = Join-Path $ThirdParty 'cef-download'
$ArchivePath = Join-Path $DownloadDir $Archive
$VersionFile = Join-Path $Target 'GOTTHARD_CEF_VERSION'

# Déjà installé dans la bonne version : rien à faire.
if ((Test-Path $VersionFile) -and ((Get-Content $VersionFile -Raw).Trim() -eq $CefVersion)) {
    Write-Host "CEF $CefVersion est déjà installé dans $Target"
    exit 0
}

New-Item -ItemType Directory -Force -Path $DownloadDir | Out-Null

if (-not (Test-Path $ArchivePath)) {
    Write-Host "Téléchargement de CEF $CefVersion (~180 Mo)..."
    $tmp = "$ArchivePath.part"
    # HTTPS uniquement. curl.exe est fourni avec Windows 10/11 et affiche la progression.
    & curl.exe --fail --location --proto '=https' --tlsv1.2 --output $tmp $Url
    if ($LASTEXITCODE -ne 0) { throw "Échec du téléchargement de $Url" }
    Move-Item -Force $tmp $ArchivePath
}

# SECURITY: vérification de l'empreinte avant toute extraction.
# Le CDN ne publie que du SHA-1 ; combiné à HTTPS et à une version figée,
# cela protège contre une archive corrompue ou remplacée.
Write-Host 'Vérification de l''empreinte SHA-1...'
$actual = (Get-FileHash -Algorithm SHA1 $ArchivePath).Hash.ToLowerInvariant()
if ($actual -ne $CefSha1) {
    Remove-Item -Force $ArchivePath
    throw "Empreinte invalide pour $Archive (attendu $CefSha1, obtenu $actual). Archive supprimée."
}

Write-Host 'Extraction...'
if (Test-Path $Target) { Remove-Item -Recurse -Force $Target }
$extractDir = Join-Path $DownloadDir 'extract'
if (Test-Path $extractDir) { Remove-Item -Recurse -Force $extractDir }
New-Item -ItemType Directory -Force -Path $extractDir | Out-Null
# tar.exe (bsdtar) est fourni avec Windows 10/11 et gère le .tar.bz2.
& "$env:SystemRoot\System32\tar.exe" -xjf $ArchivePath -C $extractDir
if ($LASTEXITCODE -ne 0) { throw 'Échec de l''extraction.' }
Move-Item (Join-Path $extractDir $CefName) $Target
Remove-Item -Recurse -Force $extractDir
Set-Content -Path $VersionFile -Value $CefVersion -Encoding ascii

Write-Host "CEF $CefVersion installé dans $Target"
