<#
  PDF Atölyesi — Windows derleme betiği (yerel bilgisayar ve GitHub Actions aynı betiği kullanır)

  Gerekenler (bir kez kurulur):
    - Visual Studio 2022 Community veya "Build Tools for Visual Studio 2022"
      ("C++ ile masaüstü geliştirme" iş yükü seçili olmalı)
    - Git        (https://git-scm.com)
    - Python 3   (Qt'yi indirmek için kullanılır)
  Qt ve MuPDF bu betik tarafından deps\ klasörüne otomatik indirilir ve derlenir.

  Kullanım (PowerShell):
    powershell -ExecutionPolicy Bypass -File scripts\build-windows.ps1
  Çıktı:
    dist\PDFAtolyesi\PDFAtolyesi.exe   ve   PDFAtolyesi-windows.zip
#>
param(
    [string]$QtVersion = "6.8.3",
    [string]$MuPdfVersion = "1.26.10",
    [switch]$NoTests
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
$Deps = Join-Path $Root "deps"
New-Item -ItemType Directory -Force -Path $Deps | Out-Null

function Adim($m) { Write-Host "`n=== $m ===" -ForegroundColor Cyan }

# ---------------------------------------------------------------- Visual Studio ortamı
function Enter-VsDev {
    if (Get-Command cl.exe -ErrorAction SilentlyContinue) { return }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw "Visual Studio 2022 bulunamadı. 'Build Tools for Visual Studio 2022' kurun (C++ masaüstü iş yükü)." }
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw "Visual Studio'da C++ araçları yok. Visual Studio Installer'dan 'C++ ile masaüstü geliştirme'yi ekleyin." }
    $vcvars = Join-Path $vs "VC\Auxiliary\Build\vcvars64.bat"
    # SDK sürümünü açıkça ver: aksi halde vcvars eski (8.1) SDK'yı seçebilir
    cmd /c "`"$vcvars`" $($Sdk.Version) >nul && set" | ForEach-Object {
        if ($_ -match "^([^=]+)=(.*)$") { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
}

# ---------------------------------------------------------------- Windows SDK
# C/C++ standart başlıkları (stddef.h, stdio.h, windows.h...) Windows 10/11 SDK ile gelir.
function Find-WindowsSdk {
    $kokler = @()
    foreach ($anahtar in @("HKLM:\SOFTWARE\WOW6432Node\Microsoft\Microsoft SDKs\Windows\v10.0",
                           "HKLM:\SOFTWARE\Microsoft\Microsoft SDKs\Windows\v10.0")) {
        $k = Get-ItemProperty -Path $anahtar -ErrorAction SilentlyContinue
        if ($k -and $k.InstallationFolder) { $kokler += $k.InstallationFolder }
    }
    $kokler += "${env:ProgramFiles(x86)}\Windows Kits\10\"
    foreach ($kok in $kokler | Select-Object -Unique) {
        $inc = Join-Path $kok "Include"
        if (-not (Test-Path $inc)) { continue }
        $surum = Get-ChildItem $inc -Directory -ErrorAction SilentlyContinue |
            Where-Object { $_.Name -match "^10\.0\.\d+\.\d+$" -and
                           (Test-Path (Join-Path $_.FullName "ucrt\stddef.h")) -and
                           (Test-Path (Join-Path $_.FullName "um\windows.h")) } |
            Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
        if ($surum) { return @{ Root = $kok; Version = $surum.Name } }
    }
    return $null
}

Adim "Windows SDK"
$Sdk = Find-WindowsSdk
if (-not $Sdk) {
    Write-Host @"

Windows 10/11 SDK bulunamadı. Derleyicinin standart başlık dosyaları (stddef.h, stdio.h,
windows.h) bu pakettedir. Kurmak için:
  1. Başlat menüsünden 'Visual Studio Installer'ı açın.
  2. Kurulu Visual Studio / Build Tools için 'Değiştir'e tıklayın.
  3. 'Tek tek bileşenler' sekmesinde 'Windows 11 SDK' (en yeni sürüm) işaretleyin.
     (veya 'C++ ile masaüstü geliştirme' iş yükünün sağ panelinde Windows 11 SDK seçili olsun)
  4. 'Değiştir' ile kurun, bu pencereyi kapatıp derle.bat'ı yeniden çalıştırın.
"@ -ForegroundColor Yellow
    throw "Windows 10/11 SDK kurulu değil."
}
Write-Host "Windows SDK $($Sdk.Version)  ($($Sdk.Root))"

Adim "Visual Studio ortamı"
Enter-VsDev
if (-not ($env:INCLUDE -like "*ucrt*")) {
    throw "Visual Studio ortamı Windows SDK'yı görmüyor. Visual Studio Installer'dan Windows 11 SDK'yı kurun."
}
foreach ($arac in @("git", "cmake", "ninja", "msbuild")) {
    if (-not (Get-Command $arac -ErrorAction SilentlyContinue)) { throw "'$arac' bulunamadı." }
}

# ---------------------------------------------------------------- Qt
$QtDir = Join-Path $Deps "Qt\$QtVersion\msvc2022_64"
if (-not (Test-Path (Join-Path $QtDir "bin\windeployqt.exe"))) {
    Adim "Qt $QtVersion indiriliyor (aqtinstall)"
    python -m pip install --upgrade --quiet aqtinstall
    python -m aqt install-qt windows desktop $QtVersion win64_msvc2022_64 -O (Join-Path $Deps "Qt")
    if ($LASTEXITCODE -ne 0) { throw "Qt indirilemedi." }
}

# ---------------------------------------------------------------- MuPDF
$MuSrc = Join-Path $Deps "mupdf-$MuPdfVersion"
$MuInst = Join-Path $Deps "mupdf-install-$MuPdfVersion"
if (-not (Test-Path (Join-Path $MuInst "lib\libmupdf.lib"))) {
    if (-not (Test-Path $MuSrc)) {
        Adim "MuPDF $MuPdfVersion indiriliyor"
        git clone --depth 1 --branch $MuPdfVersion `
            https://github.com/ArtifexSoftware/mupdf.git $MuSrc
        if ($LASTEXITCODE -ne 0) { throw "MuPDF indirilemedi." }
    }
    # Alt modüller tek tek indirilir: sığ (--depth 1) indirme bir modülde başarısız olursa o modül tam indirilir.
    $modYollari = @(git -C $MuSrc config --file .gitmodules --get-regexp "^submodule\..*\.path$" |
        ForEach-Object { ($_ -split " ", 2)[1] })
    foreach ($m in $modYollari) {
        Adim "Alt modül: $m"
        git -C $MuSrc submodule update --init --depth 1 -- $m
        if ($LASTEXITCODE -ne 0) {
            Write-Host "Sığ indirme olmadı, tam indiriliyor: $m" -ForegroundColor Yellow
            git -C $MuSrc submodule update --init -- $m
            if ($LASTEXITCODE -ne 0) { throw "Alt modül indirilemedi: $m" }
        }
    }
    Adim "MuPDF derleniyor (ilk seferde 10-20 dakika sürer)"
    # Qt uygulamaları DLL çalışma zamanı (/MD) kullanır; MuPDF de aynısıyla derlenmeli.
    $props = Join-Path $Deps "mupdf-md.props"
    @"
<Project xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <ItemDefinitionGroup>
    <ClCompile>
      <RuntimeLibrary>MultiThreadedDLL</RuntimeLibrary>
    </ClCompile>
  </ItemDefinitionGroup>
</Project>
"@ | Set-Content -Encoding UTF8 $props
    $sln = Join-Path $MuSrc "platform\win32\mupdf.sln"
    # Önceki başarısız denemenin ara dosyalarını temizle
    foreach ($ara in @("platform\win32\x64", "platform\win32\Release")) {
        $y = Join-Path $MuSrc $ara
        if (Test-Path $y) { Remove-Item -Recurse -Force $y }
    }
    msbuild $sln /m /nologo /verbosity:minimal /t:libmupdf `
        /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143 `
        "/p:WindowsTargetPlatformVersion=$($Sdk.Version)" "/p:ForceImportAfterCppTargets=$props"
    if ($LASTEXITCODE -ne 0) { throw "MuPDF derlenemedi." }
    New-Item -ItemType Directory -Force -Path (Join-Path $MuInst "lib") | Out-Null
    Copy-Item -Recurse -Force (Join-Path $MuSrc "include") $MuInst
    Get-ChildItem (Join-Path $MuSrc "platform\win32\x64\Release") -Filter *.lib |
        Copy-Item -Destination (Join-Path $MuInst "lib") -Force
}

# ---------------------------------------------------------------- PDF Atölyesi
Adim "PDF Atölyesi derleniyor"
$Build = Join-Path $Root "build"
# OCR yalnızca MuPDF Tesseract ile derlendiyse açılır
$Ocr = "OFF"
if (Test-Path (Join-Path $MuInst "lib\libtesseract.lib")) { $Ocr = "ON" }
else { Write-Host "Uyarı: libtesseract.lib bulunamadı; OCR kapalı derlenecek." -ForegroundColor Yellow }
cmake -S $Root -B $Build -G Ninja -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_PREFIX_PATH=$QtDir" "-DMUPDF_ROOT=$MuInst" "-DPA_OCR=$Ocr"
if ($LASTEXITCODE -ne 0) { throw "CMake yapılandırması başarısız." }
cmake --build $Build --parallel
if ($LASTEXITCODE -ne 0) { throw "Derleme başarısız." }

if (-not $NoTests) {
    Adim "Testler"
    $env:PATH = "$QtDir\bin;$env:PATH"
    & (Join-Path $Build "core_tests.exe") (Join-Path $Root "tests\fixtures")
    if ($LASTEXITCODE -ne 0) { throw "Çekirdek testleri başarısız." }
}

Adim "Dağıtım klasörü hazırlanıyor"
$Dist = Join-Path $Root "dist\PDFAtolyesi"
if (Test-Path $Dist) { Remove-Item -Recurse -Force $Dist }
New-Item -ItemType Directory -Force -Path $Dist | Out-Null
Copy-Item (Join-Path $Build "PDFAtolyesi.exe") $Dist
& (Join-Path $QtDir "bin\windeployqt.exe") --release --no-translations --no-system-d3d-compiler `
    --no-opengl-sw --no-compiler-runtime (Join-Path $Dist "PDFAtolyesi.exe")
# Visual C++ çalışma zamanı DLL'leri (kullanıcıda VC++ Redistributable olmasa da çalışsın)
if ($env:VCToolsRedistDir) {
    Get-ChildItem -Recurse (Join-Path $env:VCToolsRedistDir "x64") -Filter "*.dll" |
        Where-Object { $_.FullName -match "Microsoft\.VC\d+\.CRT" } |
        Copy-Item -Destination $Dist -Force
}
# OCR dil dosyaları (Türkçe + İngilizce, tessdata_fast)
if ($Ocr -eq "ON") {
    $Tess = Join-Path $Deps "tessdata"
    New-Item -ItemType Directory -Force -Path $Tess | Out-Null
    foreach ($dil in @("tur", "eng")) {
        $hedef = Join-Path $Tess "$dil.traineddata"
        if (-not (Test-Path $hedef)) {
            Adim "OCR dil dosyası indiriliyor: $dil"
            Invoke-WebRequest -UseBasicParsing -OutFile $hedef `
                "https://github.com/tesseract-ocr/tessdata_fast/raw/main/$dil.traineddata"
        }
    }
    Copy-Item -Recurse -Force $Tess (Join-Path $Dist "tessdata")
}
foreach ($f in @("LICENSE", "OKUBENI.md")) {
    if (Test-Path (Join-Path $Root $f)) { Copy-Item (Join-Path $Root $f) $Dist }
}
$Zip = Join-Path $Root "PDFAtolyesi-windows.zip"
if (Test-Path $Zip) { Remove-Item $Zip }
Compress-Archive -Path $Dist -DestinationPath $Zip
Write-Host "`nHazır: $Dist\PDFAtolyesi.exe`n       $Zip" -ForegroundColor Green
