#pragma once
// Dönüştürme ve belge araçları: resim, metin, HTML, Markdown, Word (DOCX/ODT), Excel,
// PowerPoint, PDF/A, resim çıkarma, sıkıştırma, gri tonlama, OCR, karşılaştırma ve
// erişilebilirlik denetimi.

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

namespace pa {
class Document;
namespace reflow { struct Page; }

namespace convert {

// İlerleme bildirimi: (yapılan, toplam). false döndürürse işlem iptal edilir.
using Progress = std::function<bool(int done, int total)>;

QStringList exportImages(const Document &doc, const QList<int> &pages, const QString &dir, const QString &baseName,
                         const QString &format, int dpi, int jpegQuality = 90, const Progress &p = {});
void exportText(const Document &doc, const QString &path, const QList<int> &pages = {});
void exportHtml(const Document &doc, const QString &path, bool images = true);
void exportMarkdown(const Document &doc, const QString &path);
// Word: "docx" için Editable (varsayılan) paragraf/başlık/liste/tablo/resim yapısını çözümleyerek gerçek, düzenlenebilir
// belge üretir; Layout her metin parçasını sayfadaki konumunda tutar (görünüm aslına yakın, düzenlemesi zor).
// "odt" her zaman Layout (MuPDF yazıcısı) kullanır.
enum class WordMode { Editable, Layout };
void exportWord(const Document &doc, const QString &path, const QString &format = QStringLiteral("docx"), const Progress &p = {},
                WordMode mode = WordMode::Editable, const QList<int> &pages = {});
void exportWordEditable(const Document &doc, const QString &path, const Progress &p = {}, const QList<int> &pages = {});
// Excel: Tables (varsayılan) çizgili/çizgisiz tabloları gerçek tablo olarak çıkarır (sayfalara yayılan tablolar birleşir,
// sayılar sayı olarak yazılır); tablo yoksa ya da PerPage seçilirse her sayfa bir çalışma sayfasıdır.
enum class ExcelMode { Tables, PerPage };
void exportExcel(const Document &doc, const QString &path, const QList<int> &pages = {}, ExcelMode mode = ExcelMode::Tables);
// PowerPoint: editable=true: sayfa görünümü (metin silinmiş) arka plan + düzenlenebilir metin kutuları ve tablolar;
// false: her sayfa tek resim.
void exportPowerPoint(const Document &doc, const QString &path, int dpi = 150, const Progress &p = {}, bool editable = true);
// (dahili) OfficeExport.cpp
bool exportExcelTables(const Document &doc, const QString &path, const QList<int> &pages);
QByteArray slaytArkaPlani(const Document &doc, const reflow::Page &pg, int dpi);
QString slaytSekilleri(const reflow::Page &pg, double olcek, double ofsX, double ofsY, int baslangicId);
// PDF/A-2b'ye yaklaştırma: renk profili, XMP, şifre/betik temizliği. Uyumluluk doğrulanmaz.
QStringList exportPdfA(const Document &doc, const QString &path);
// Gömülü resimleri dosyaya çıkarır (JPEG olanlar olduğu gibi)
QStringList extractImages(const Document &doc, const QString &dir, int minSize = 16);

// ---- belge üzerinde ----
void recompressImages(Document &doc, int dpi, int jpegQuality);
void toGrayscale(Document &doc);

// ---- OCR ----
// Tesseract dil verisi klasörü ve diller ("tur+eng"). Sayfalara görünmez metin katmanı ekler.
bool ocrAvailable();
int ocrPages(Document &doc, const QList<int> &pages, const QString &languages, const QString &tessdata, int dpi = 300,
             const Progress &p = {});

// ---- karşılaştırma ----
struct PageDiff {
    int page = 0;          // yeni belgedeki sayfa
    int inserted = 0, deleted = 0;
    QStringList deletedSnippets;
};
// Yeni belgede eklenen sözcükleri vurgular, silinenleri not olarak ekler; sonuç yeni belgeye yazılır
QList<PageDiff> compareDocuments(const Document &oldDoc, Document &newDoc);

// ---- erişilebilirlik ----
struct Check {
    enum Status { Pass, Warning, Fail, Info } status = Pass;
    QString title, detail;
};
QList<Check> accessibilityCheck(const Document &doc);
QString accessibilityReportHtml(const Document &doc, const QList<Check> &checks);

} // namespace convert
} // namespace pa
