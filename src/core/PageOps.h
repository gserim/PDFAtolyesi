#pragma once
// Sayfa işlemleri. Her fonksiyon tek bir geri alınabilir adım oluşturur.

#include <QList>
#include <QSizeF>
#include <QString>

namespace pa {
class Document;

namespace pages {

// "1-3, 5, 8-, tek, çift" -> sıfır tabanlı sıralı liste. Boş metin = tüm sayfalar.
// Geçersiz girdide MuError fırlatır.
QList<int> parseRanges(const QString &text, int pageCount);

void rotate(Document &doc, const QList<int> &pages, int delta);
void remove(Document &doc, const QList<int> &pages);
void rearrange(Document &doc, const QList<int> &order);
void move(Document &doc, const QList<int> &pages, int before);
void reverse(Document &doc);
void insertBlank(Document &doc, int at, QSizeF size);
int insertFromFile(Document &doc, const QString &path, int at, const QString &password = {});
void duplicate(Document &doc, const QList<int> &pages);
void extract(const Document &doc, const QList<int> &pages, const QString &outPath);

} // namespace pages
} // namespace pa
