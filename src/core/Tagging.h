#pragma once
// Erişilebilirlik etiketleme (etiketli PDF): sayfa içeriğini mizanpaj çözümlemesine göre başlık, paragraf,
// liste, tablo ve şekil yapı öğelerine ayırır; içerik akışına işaretli içerik (BDC/EMC + MCID) ekler,
// StructTreeRoot / ParentTree / MarkInfo / Lang yazar, bağlantı ve form alanlarını OBJR ile yapıya bağlar.
// Süs içerik (çizgiler, üst/alt bilgi, tam sayfa arka plan) /Artifact olarak işaretlenir.
//
// Sınırlar: Form XObject içindeki metin ayrıca etiketlenmez (tek parça olarak sayılır); çok sütunlu
// sayfalarda okuma sırası mizanpaj çözümlemesinin sırasıdır.

#include <QList>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <functional>

namespace pa {
class Document;

namespace tagging {

struct Options {
    QString language = QStringLiteral("tr-TR");
    QString title;                    // boş değilse belge başlığı olarak yazılır
    bool firstRowHeader = true;       // tabloların ilk satırı başlık hücreleri (TH)
    QString placeholderAlt;           // doluysa alternatif metni olmayan şekillere yazılır
    bool replace = false;             // belge zaten etiketliyse eski etiketleri kaldırıp yeniden etiketle
};

struct Report {
    int pages = 0, headings = 0, paragraphs = 0, lists = 0, listItems = 0, tables = 0, tableCells = 0;
    int figures = 0, links = 0, forms = 0, artifacts = 0, markedSequences = 0;
    QStringList warnings;
};

bool isTagged(const Document &doc);
// Tek işlemde (geri alınabilir) etiketler. Çağıran sonra kaydeder.
Report autoTag(Document &doc, const Options &opt, const std::function<bool(int done, int total)> &progress = {});
// Yapı ağacını, işaretli içerik sarmalayıcılarını ve StructParent anahtarlarını kaldırır
void removeTags(Document &doc);

struct FigureInfo {
    int page = 0;
    int objNum = 0;                   // yapı öğesinin nesne numarası
    QRectF box;                       // sayfa uzayında (sol üst başlangıç); bilinmiyorsa boş
    QString alt;
};
QList<FigureInfo> figures(const Document &doc);
void setFigureAlt(Document &doc, int objNum, const QString &alt);

// Yapı özeti (denetim ve testler için)
struct Summary {
    int headings = 0, headingSkips = 0, paragraphs = 0, lists = 0, tables = 0, tablesWithHeader = 0;
    int figures = 0, figuresWithAlt = 0, links = 0, forms = 0, firstHeadingLevel = 0;
    int mcids = 0;                    // yapı ağacından işaretli içeriğe bağlanan sayısı
    QList<int> headingLevels;
};
Summary summary(const Document &doc);

} // namespace tagging
} // namespace pa
