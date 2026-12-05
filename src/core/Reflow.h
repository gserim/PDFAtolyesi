#pragma once
// Mizanpaj çözümleme: sayfa içeriğini paragraf, başlık, liste, tablo ve resim bloklarına ayırır.
// Word / PowerPoint / Excel dışa aktarımının ortak temelidir.

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

namespace pa {
class Document;
}

namespace pa::reflow {

struct Run {
    QString text;
    QString font;               // temizlenmiş aile adı
    double size = 11;
    QColor color = Qt::black;
    bool bold = false, italic = false;
    bool pageNumber = false;    // sayfa numarası alanı (üst/alt bilgi)
};

enum class Align { Left, Center, Right, Justify };
enum class ListKind { None, Bullet, Number };

struct Para {
    QList<Run> runs;
    Align align = Align::Left;
    double spaceBefore = 0;     // pt
    double lineMultiple = 1.0;  // 1 = tek aralık
    int headingLevel = 0;       // 0 = gövde
    ListKind list = ListKind::None;
    int listLevel = 0;
    QString numFmt;             // "decimal", "lowerLetter", ...
    int listStart = 1;
    int listGroup = 0;          // aynı numaralı listeye ait öğeler aynı değeri taşır
    double indentLeft = 0;      // pt (içerik sol kenarına göre)
    double firstLine = 0;       // pt (negatif = asılı girinti)
    QRectF box;                 // sayfa uzayında
    QList<QRectF> lineBoxes;    // her satırın sınırı
    double firstBaseline = 0, lastBaseline = 0;
    int lineCount = 1;
    double size = 11;           // baskın yazı boyutu
    QString plain() const;
};

struct Cell {
    int row = 0, col = 0, rowSpan = 1, colSpan = 1;
    QList<Para> paras;
    QRectF box;
    QString plain() const;
};

struct Table {
    QRectF box;
    QVector<double> colEdges, rowEdges;   // kenar koordinatları (cols+1, rows+1)
    QList<Cell> cells;
    bool ruled = true;                    // çizgili mi
    int rows() const { return qMax(0, int(rowEdges.size()) - 1); }
    int cols() const { return qMax(0, int(colEdges.size()) - 1); }
    // satır/sütun ızgarası (birleşik hücreler yalnızca sol üstte metin taşır)
    QList<QStringList> grid() const;
};

struct Image {
    QRectF box;
    QByteArray data;
    QString ext;                // "png" | "jpeg"
};

struct Block {
    enum Type { Paragraph, TableBlock, ImageBlock } type = Paragraph;
    Para para;
    Table table;
    Image image;
    QRectF box;
};

struct Page {
    int index = 0;
    QSizeF size;
    QRectF content;             // metin/nesne kapsamı
    QList<Block> blocks;
    bool hasScanImage = false;  // tüm sayfayı kaplayan resim bulundu (taranmış belge)
    QList<Image> backgrounds;   // tüm sayfa resimleri (varsayılan olarak akışa konmaz)
};

struct Options {
    bool tables = true;
    bool borderlessTables = true;
    bool headings = true;
    bool lists = true;
    bool headersFooters = true;
    bool images = true;
};

struct Result {
    QList<Page> pages;
    QList<Para> header, footer;     // belge genelinde yinelenen satırlar
    double bodySize = 11;
};

using Progress = std::function<bool(int done, int total)>;

Result analyze(const Document &doc, const QList<int> &pages, const Options &opt = {}, const Progress &p = {});

// Yazı tipi adı temizleme ("ABCDEF+ArialMT" → "Arial"); kalın/italik bilgisini döndürür
QString cleanFontName(const QString &raw, bool *bold = nullptr, bool *italic = nullptr);

} // namespace pa::reflow
