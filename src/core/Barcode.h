#pragma once
// Barkod üretimi: QR, Code 128, Code 39, EAN-13. Sonuç beyaz zeminli QImage'dır;
// sayfaya marks::insertImage ile yerleştirilir.

#include <QImage>
#include <QString>

namespace pa::barcode {

enum class Type { QR, Code128, Code39, EAN13 };
QString typeName(Type t);

enum class QrLevel { Low, Medium, Quartile, High };

// Metin bu türde kodlanabilir mi? error doluysa nedeni yazılır.
bool valid(Type t, const QString &text, QString *error = nullptr);

// scale: bir modülün piksel boyu. height (yalnız 1B kodlar): çubuk yüksekliği (piksel, 0 = otomatik).
// Geçersiz metinde MuError fırlatır.
QImage render(Type t, const QString &text, int scale = 4, QrLevel level = QrLevel::Medium, int height = 0,
              bool humanReadable = true);

// QR modül matrisi (testler için): true = koyu
QList<QList<bool>> qrModules(const QString &text, QrLevel level, int *version = nullptr);

} // namespace pa::barcode
