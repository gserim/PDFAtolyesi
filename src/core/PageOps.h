#pragma once
// Sayfa işlemleri. Her fonksiyon tek bir geri alınabilir adım oluşturur.

#include <QList>
#include <QSizeF>
#include <QString>
#include <QStringList>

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
// pages sayfalarını dosyadaki srcStart'tan (sıfır tabanlı) başlayan sayfalarla değiştirir
void replace(Document &doc, const QList<int> &pages, const QString &path, int srcStart, const QString &password = {});
// Belgeyi parçalara ayırır; oluşturulan dosyaların yollarını döndürür.
// everyN > 0: her N sayfada bir; aksi halde ranges ("1-3;4-8;9-") ile.
QStringList split(const Document &doc, int everyN, const QString &ranges, const QString &outDir, const QString &baseName);
void extract(const Document &doc, const QList<int> &pages, const QString &outPath);

} // namespace pages
} // namespace pa
