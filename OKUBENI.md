# PDF Atölyesi 3 (C++ / Qt / MuPDF)

PDF Atölyesi'nin C++ ile yeniden yazılan sürümü. Çekirdek MuPDF'in C arayüzünü,
arayüz Qt 6 Widgets'ı kullanır. Python sürümüne göre daha hızlı açılır, daha az bellek
kullanır ve tek klasörlük bir Windows programı olarak dağıtılır.

## Taşıma durumu

| Aşama | İçerik | Durum |
|---|---|---|
| 1 | Görüntüleyici (kesintisiz / tek / iki sayfa), sekmeler, 12 sekmeli şerit menü, Dosya ekranı, Hızlı Başlatma, sayfa küçük resimleri, yer imleri paneli, arama, bağlantılar, anlık görüntü, sayfa işlemleri, yer imi araçları, parola, yazdırma, koyu tema, geri al / yinele | **Tamam** |
| 2 | Yorum ve çizim araçları (vurgu, altı/üstü çizili, dalgalı, metni değiştir, not, daktilo, metin kutusu, çağrı, çizgi, ok, dikdörtgen, elips, çokgen, bulut, kalem, silgi), damgalar (Türkçe hazır + özel + resimden), imza görseli (çiz / yaz / resimden), mesafe-çevre-alan ölçümü ve ölçek, bağlantı ekleme/silme, URL'leri bağlantıya çevirme, dosya eki, seç-taşı-boyutlandır, biçim grubu, yorumlar paneli, yorum özeti PDF'i, XFDF içe/dışa aktarma, düzleştirme | **Tamam** |
| 3 | Metin ve resim düzenleme, özellikler paneli, formlar (alan özellikleriyle), karartma, filigran / üst-alt bilgi, dijital imza (USB tokenlı e-imza ve zaman damgası dahil) | Sırada |
| 4 | OCR, Word / Excel / PowerPoint dönüşümleri, Araçlar Merkezi, karşılaştırma, erişilebilirlik, sesli okuma | Planlandı |

Henüz taşınmamış komutlar şerit menüde **soluk** görünür; üzerine gelince hangi aşamada
geleceği yazar. Bu özellikler için şimdilik Python sürümü kullanılabilir.

## Mimari

```
src/core/      MuPDF sarmalayıcı (arayüzden bağımsız, testli)
  MuContext    bağlam, kilitler, setjmp hatalarını C++ istisnasına çeviren muCall()
  Document     açma/kaydetme/şifreleme, çizim, metin, arama, bağlantılar, meta veri,
               MuPDF journal tabanlı geri al / yinele (yalnızca değişen nesneler saklanır)
  PageOps      döndür, sil, sırala, taşı, ekle, çoğalt, ayır
  Outline      yer imi okuma / yazma
  Annotations  yorum oluşturma / düzenleme / silme, bağlantılar, ölçüm, XFDF, düzleştirme
src/ui/        Qt arayüzü (şerit, Dosya ekranı, sayfa görünümü, paneller)
tests/         çekirdek testleri (tests/fixtures örnek PDF'leri)
scripts/       Windows ve Linux derleme betikleri
```

## Windows'ta derleme

### Yol 1 — GitHub ile otomatik (önerilen)
1. GitHub'da yeni bir depo oluşturun ve bu klasörün içeriğini yükleyin.
2. Her yüklemede **Actions** sekmesinde "Windows derlemesi" çalışır (ilk seferde ~40 dk,
   sonra önbellek sayesinde ~5 dk).
3. Bitince çalışmanın sayfasından **PDFAtolyesi-windows** dosyasını indirin, açın,
   `PDFAtolyesi.exe`'yi çalıştırın.
4. `v3.0.0` gibi bir etiket gönderirseniz zip otomatik olarak **Releases** sayfasına eklenir.

### Yol 2 — Kendi bilgisayarınızda
1. Bir kez kurun:
   - **Build Tools for Visual Studio 2022** (veya VS 2022 Community) → "C++ ile masaüstü geliştirme"
     iş yükü **ve Windows 11 SDK** (Visual Studio Installer → Değiştir → Tek tek bileşenler)
   - **Git** ve **Python 3** (Python yalnızca Qt'yi indirmek için kullanılır)
2. `derle.bat` dosyasına çift tıklayın. Qt ve MuPDF `deps\` klasörüne indirilir ve derlenir
   (ilk seferde 20-40 dakika, sonra birkaç dakika).
3. Çıktı: `dist\PDFAtolyesi\PDFAtolyesi.exe` ve paylaşmaya hazır `PDFAtolyesi-windows.zip`.

## Linux'ta derleme
`scripts/build-linux.sh [Qt-kurulum-yolu]` — Qt 6.5+, CMake, Ninja, g++ gerekir.

## Lisans
MuPDF AGPL-3.0 lisanslı olduğu için PDF Atölyesi de **AGPL-3.0** ile dağıtılmalıdır:
programı başkalarına verirken kaynak kodunu da verin (GitHub deposu bunu kendiliğinden sağlar).
Kapalı kaynak / ticari dağıtım için Artifex'ten MuPDF ticari lisansı gerekir.
Qt LGPL-3.0 ile dinamik bağlanır (windeployqt DLL'leri ayrı dosya olarak kopyalar).
Font Awesome Free simgeleri: CC BY 4.0, yazı tipi SIL OFL 1.1.
Tam lisans metni `LICENSE` dosyasındadır.
