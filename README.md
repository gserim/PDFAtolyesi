# PDF Atölyesi

Ücretsiz, açık kaynaklı (AGPL-3.0) PDF düzenleyici. PDF-XChange Editor / Acrobat Pro benzeri bir şerit arayüzle
görüntüleme, yorumlama, sayfa işlemleri, metin ve nesne düzenleme, formlar, dijital imza (PAdES-LTV, belge zaman damgası),
OCR, Word/Excel/PowerPoint dönüşümü, karartma, erişilebilir (etiketli) PDF ve toplu işlemler sunar.

C++20 · MuPDF 1.26 · Qt 6.8 Widgets · Windows 10/11

## Derleme (Windows)

Visual Studio 2022 (C++ iş yükü + Windows SDK), Git, CMake, Ninja ve Python gerekir.
Depoyu indirip `derle.bat` dosyasına çift tıklayın: Qt ve MuPDF otomatik indirilir, program derlenir, testler çalışır ve
`PDFAtolyesi-windows.zip` oluşur. Ayrıntılar ve özellik listesi için [OKUBENI.md](OKUBENI.md).

GitHub Actions ile derleme için `.github/workflows/windows.yml` kullanılabilir.

## Lisans

AGPL-3.0 — bkz. [LICENSE](LICENSE). Üçüncü taraf bileşenler: [THIRD_PARTY.md](THIRD_PARTY.md).
