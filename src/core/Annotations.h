#pragma once
// Açıklamalar (yorumlar), bağlantılar ve yorum alışverişi (XFDF).
//
// Koordinatlar Document ile aynıdır: punto, sol üst başlangıçlı, sayfa döndürmesi
// uygulanmış. Bir açıklama, sayfadaki PDF nesne numarasıyla (id) tanımlanır; bu
// numara geri al / yinele ve kaydetme sonrasında da değişmez.
//
// Değişiklik yapan tüm işlevler kendi geri alma adımını açar (Document::edit).

#include <QByteArray>
#include <QColor>
#include <QDateTime>
#include <QImage>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QString>

namespace pa {

class Document;

struct AnnotStyle {
    QColor color = QColor(0xe5, 0x39, 0x35);   // çizgi / metin rengi
    QColor fill;                                // iç dolgu (geçersiz = yok)
    double width = 1.5;                         // çizgi kalınlığı (punto)
    double opacity = 1.0;                       // 0..1
    double fontSize = 12;
    bool dashed = false;
    QString author;
};

struct AnnotInfo {
    int page = -1;
    int id = 0;                 // PDF nesne numarası
    QString subtype;            // PDF alt türü: Highlight, FreeText...
    QString intent;             // IT (ör. FreeTextTypeWriter, LineDimension)
    QRectF rect;                // görsel sınırlar
    QString contents, author, subject, icon;
    QDateTime modified;
    QColor color, fill;
    double opacity = 1.0;
    double width = 0;
    double fontSize = 0;
    bool hasFill = false;       // bu tür iç dolgu destekliyor mu
    bool hasWidth = false;      // çizgi kalınlığı destekliyor mu
    bool resizable = true;      // tutamaçlarla boyutlandırılabilir mi
    bool hasFile = false;       // dosya eki taşıyor mu
    QString fileName;
};

// Ölçüm ölçeği: kağıttaki `paper` birim = gerçekte `real` birim.
struct MeasureScale {
    double paper = 1;  QString paperUnit = QStringLiteral("cm");
    double real = 1;   QString realUnit = QStringLiteral("cm");
    int decimals = 2;
    double toReal(double points) const;           // uzunluk
    double areaToReal(double squarePoints) const; // alan
    QString lengthText(double points) const;
    QString areaText(double squarePoints) const;
    static double unitInPoints(const QString &unit);   // 1 birim kaç punto
};

// Türkçe gösterim adı ("Vurgu", "Metin Kutusu"...)
QString annotTypeName(const QString &subtype, const QString &intent = {});

namespace annots {

// ---- okuma ----
QList<AnnotInfo> list(const Document &doc, int page);
QList<AnnotInfo> listAll(const Document &doc);
bool find(const Document &doc, int page, int id, AnnotInfo &out);
int hitTest(const Document &doc, int page, QPointF pos, double tolerance = 3);
QList<int> hitTestPath(const Document &doc, int page, const QList<QPointF> &path, double tolerance = 4);

// ---- oluşturma (yeni açıklamanın id'sini döndürür) ----
int addNote(Document &doc, int page, QPointF pos, const QString &text, const AnnotStyle &st);
// border=false: daktilo (kenarlıksız, saydam). callout geçerliyse çağrı oku (uç noktası).
int addFreeText(Document &doc, int page, QRectF box, const QString &text, const AnnotStyle &st,
                bool border, const QPointF *calloutTip = nullptr);
// subtype: Highlight, Underline, StrikeOut, Squiggly. quads: her biri bir satır parçası.
int addTextMarkup(Document &doc, int page, const char *subtype, const QList<QRectF> &quads,
                  const AnnotStyle &st, const QString &contents = {});
int addShape(Document &doc, int page, bool ellipse, QRectF box, const AnnotStyle &st, bool cloudy = false);
int addLine(Document &doc, int page, QPointF a, QPointF b, const AnnotStyle &st, bool arrow,
            const QString &caption = {}, bool dimension = false);
int addPolygon(Document &doc, int page, const QList<QPointF> &pts, bool closed, const AnnotStyle &st,
               bool cloudy = false, const QString &contents = {}, const QString &intent = {});
int addInk(Document &doc, int page, const QList<QList<QPointF>> &strokes, const AnnotStyle &st);
int addStamp(Document &doc, int page, QRectF box, const QImage &image, const QString &name,
             const AnnotStyle &st);
int addCaret(Document &doc, int page, QPointF pos, const QString &text, const AnnotStyle &st,
             int inReplyTo = 0);
int addFileAttachment(Document &doc, int page, QPointF pos, const QString &filePath, const AnnotStyle &st);
// Metni değiştir: üstü çizili + yerine gelecek metin için düzeltme işareti
int addReplace(Document &doc, int page, const QList<QRectF> &quads, const QString &newText, const AnnotStyle &st);

// ---- değiştirme ----
// Açıklamayı oldBox'tan newBox'a eşler (taşıma = aynı boyut, boyutlandırma = farklı boyut)
void transform(Document &doc, int page, int id, QRectF oldBox, QRectF newBox);
void setProperties(Document &doc, int page, int id, const AnnotInfo &props);
void remove(Document &doc, int page, int id);
void removeMany(Document &doc, int page, const QList<int> &ids);
int removeAll(Document &doc);
void flatten(Document &doc);                // tüm açıklamaları sayfa içeriğine işler
QByteArray attachmentData(const Document &doc, int page, int id, QString *fileName = nullptr);

// ---- bağlantılar ----
// target: "https://..." / "mailto:..." ya da belge içi sayfa için "#page=N" (1 tabanlı)
void addLink(Document &doc, int page, QRectF box, const QString &target);
bool removeLinkAt(Document &doc, int page, QPointF pos);
int removeWebLinks(Document &doc);
int autoLinkUrls(Document &doc);

// ---- yorum alışverişi ----
QByteArray exportXfdf(const Document &doc, const QString &pdfFileName = {});
int importXfdf(Document &doc, const QByteArray &xfdf);   // içe aktarılan açıklama sayısı

} // namespace annots
} // namespace pa
