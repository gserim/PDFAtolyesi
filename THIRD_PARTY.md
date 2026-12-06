# Üçüncü taraf bileşenler

| Bileşen | Kullanım | Lisans |
|---|---|---|
| MuPDF (Artifex) | PDF çekirdeği, görüntüleme, OCR bağlantısı | AGPL-3.0 |
| Tesseract OCR, Leptonica | Metin tanıma (MuPDF içinde) | Apache-2.0, BSD |
| HarfBuzz, FreeType, OpenJPEG, JBIG2dec, libjpeg, zlib, Little CMS, ZXing-C++, Zint, Brotli, Gumbo | MuPDF bağımlılıkları | ilgili açık kaynak lisansları (MuPDF kaynağında `thirdparty/`) |
| Qt 6.8 (Widgets, Gui, Core, PrintSupport, Concurrent) | Arayüz | LGPL-3.0 (dinamik bağlanır) |
| Font Awesome Free | Simgeler (`resources/fonts`) | simgeler CC BY 4.0, yazı tipi SIL OFL 1.1 |
| tessdata_fast (tur, eng) | OCR dil verisi (derleme sırasında indirilir) | Apache-2.0 |
| OpenSSL | Yalnızca Linux derlemesinde imza | Apache-2.0 |

Windows derlemesi imzalamada işletim sisteminin CNG/CryptoAPI bileşenlerini kullanır.
