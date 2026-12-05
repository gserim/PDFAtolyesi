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


// ---- betikler: biçimlendirme, doğrulama, hesaplama ----
// Alanın Acrobat uyumlu (AFNumber_Format, AFSimple_Calculate...) betikleri. Tanınmayan betikler
// "Özel" olarak korunur.
struct FieldScript {
    enum class Format { None, Number, Percent, Date, Time, Special, Custom } format = Format::None;
    int decimals = 2;
    int separator = 2;             // 0: 1,234.56  1: 1234.56  2: 1.234,56  3: 1234,56
    int negative = 0;              // 0 eksi işareti, 1 kırmızı, 2 parantez, 3 kırmızı parantez
    QString currency;              // ör. "₺"
    bool currencyPrepend = false;
    QString dateFormat = QStringLiteral("dd.mm.yyyy");
    QString timeFormat = QStringLiteral("HH:MM");
    int special = 2;               // 0 posta kodu, 1 posta kodu+4, 2 telefon, 3 SSN
    QString customFormat, customKeystroke;

    enum class Calc { None, Sum, Product, Average, Min, Max, Custom } calc = Calc::None;
    QStringList calcFields;        // hesaba giren alan adları
    QString customCalc;

    bool lowerLimit = false, upperLimit = false;
    double lower = 0, upper = 0;
    QString customValidate;
    bool operator==(const FieldScript &o) const;
};
FieldScript script(const Document &doc, int page, int id);
void setScript(Document &doc, int page, int id, const FieldScript &s);
// Biçim betiği uygulanmış görünen değer
QString formattedValue(Document &doc, int page, int id);
// Doğrulama betiğine göre değer kabul edilir mi
bool validateValue(Document &doc, int page, int id, const QString &value);
// Hesaplama sırasına göre tüm hesaplanan alanları yeniler
void recalculate(Document &doc);

// ---- sekme sırası ----
enum class TabMode { Unspecified, Row, Column, Structure };
QList<int> tabOrder(const Document &doc, int page);                  // alan kimlikleri, sekme sırasıyla
void setTabOrder(Document &doc, int page, const QList<int> &ids);    // verilmeyenler sona eklenir
// Alanları konumlarına göre sıralar ve sayfa sekme modunu ayarlar
void autoTabOrder(Document &doc, int page, TabMode mode = TabMode::Row);

} // namespace forms
} // namespace pa
