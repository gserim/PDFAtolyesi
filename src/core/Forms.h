#pragma once
// Form alanları (AcroForm): oluşturma, özellikler, doldurma, sıfırlama, düzleştirme,
// veri içe/dışa aktarma (JSON ve XFDF).
//
// Bir alan, sayfadaki pencere öğesinin (widget) PDF nesne numarasıyla tanımlanır.
// Radyo düğmeleri aynı adı paylaşan tek bir üst alanın çocuklarıdır.

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QRectF>
#include <QString>
#include <QStringList>

namespace pa {
class Document;

namespace forms {

enum class FieldType { Text, PushButton, CheckBox, Radio, ListBox, ComboBox, Signature, Date, Unknown };
QString typeName(FieldType t);

struct FieldInfo {
    int page = -1;
    int id = 0;                    // widget nesne numarası
    FieldType type = FieldType::Unknown;
    QString name, tooltip, value, defaultValue;
    QRectF rect;
    bool readOnly = false, required = false, multiline = false, password = false, comb = false, editable = false;
    bool multiSelect = false;
    int maxLength = 0;
    int alignment = 0;             // 0 sol, 1 orta, 2 sağ
    QStringList options;           // liste / açılır liste seçenekleri
    QString onState;               // onay kutusu / radyo için "açık" değer
    bool checked = false;
    double fontSize = 0;           // 0 = otomatik
    QColor textColor = Qt::black, borderColor, fillColor;
    double borderWidth = 1;
    QString caption;               // düğme yazısı
    QString dateFormat;            // tarih alanı biçimi (gg.aa.yyyy)
    bool isSigned = false;
};

QList<FieldInfo> list(const Document &doc, int page);
QList<FieldInfo> listAll(const Document &doc);
bool find(const Document &doc, int page, int id, FieldInfo &out);
int hitTest(const Document &doc, int page, QPointF pos);
QList<QRectF> widgetRects(const Document &doc, int page);
int count(const Document &doc);

// Yeni alan; name boşsa otomatik ad verilir. Radyo için aynı ad = aynı grup.
int create(Document &doc, int page, QRectF rect, FieldType type, const QString &name = {},
           const QStringList &options = {});
void setProperties(Document &doc, int page, int id, const FieldInfo &props);
void setRect(Document &doc, int page, int id, QRectF rect);
void remove(Document &doc, int page, int id);

// ---- doldurma ----
void setValue(Document &doc, int page, int id, const QString &value);
void setChecked(Document &doc, int page, int id, bool on);
void reset(Document &doc);
void flatten(Document &doc);

// ---- veri ----
QByteArray exportJson(const Document &doc);
QByteArray exportXfdf(const Document &doc, const QString &pdfFileName = {});
QByteArray exportCsv(const Document &doc);
int importData(Document &doc, const QByteArray &data);   // JSON ya da XFDF; doldurulan alan sayısı

} // namespace forms
} // namespace pa
