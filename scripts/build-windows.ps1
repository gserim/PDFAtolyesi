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
    cmd /c "`"$vcvars`" >nul && set" | ForEach-Object {
        if ($_ -match "^([^=]+)=(.*)$") { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
    }
}

Adim "Visual Studio ortamı"
Enter-VsDev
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
        git clone --depth 1 --branch $MuPdfVersion --recurse-submodules --shallow-submodules `
            https://github.com/ArtifexSoftware/mupdf.git $MuSrc
        if ($LASTEXITCODE -ne 0) { throw "MuPDF indirilemedi." }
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
    msbuild $sln /m /nologo /verbosity:minimal /t:libmupdf `
        /p:Configuration=Release /p:Platform=x64 /p:PlatformToolset=v143 `
        /p:WindowsTargetPlatformVersion=10.0 "/p:ForceImportAfterCppTargets=$props"
    if ($LASTEXITCODE -ne 0) { throw "MuPDF derlenemedi." }
    New-Item -ItemType Directory -Force -Path (Join-Path $MuInst "lib") | Out-Null
    Copy-Item -Recurse -Force (Join-Path $MuSrc "include") $MuInst
    Get-ChildItem (Join-Path $MuSrc "platform\win32\x64\Release") -Filter *.lib |
        Copy-Item -Destination (Join-Path $MuInst "lib") -Force
}

# ---------------------------------------------------------------- PDF Atölyesi
Adim "PDF Atölyesi derleniyor"
$Build = Join-Path $Root "build"
cmake -S $Root -B $Build -G Ninja -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_PREFIX_PATH=$QtDir" "-DMUPDF_ROOT=$MuInst"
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
foreach ($f in @("LICENSE", "OKUBENI.md")) {
    if (Test-Path (Join-Path $Root $f)) { Copy-Item (Join-Path $Root $f) $Dist }
}
$Zip = Join-Path $Root "PDFAtolyesi-windows.zip"
if (Test-Path $Zip) { Remove-Item $Zip }
Compress-Archive -Path $Dist -DestinationPath $Zip
Write-Host "`nHazır: $Dist\PDFAtolyesi.exe`n       $Zip" -ForegroundColor Green
