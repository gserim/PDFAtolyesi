#pragma once
// Yazım denetimi. Windows'ta sistemin ISpellChecker hizmeti (tr-TR, en-US ve yüklü diğer diller);
// başka sistemlerde sistem denetleyicisi yoktur (kelime listesiyle çalışan denetleyici testler için).

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <memory>

namespace pa {
class Document;

namespace spell {

struct Miss {
    int start = 0, length = 0;
};

class Checker {
public:
    virtual ~Checker() = default;
    virtual QList<Miss> check(const QString &text) = 0;
    virtual QStringList suggest(const QString &word) = 0;
    virtual void ignore(const QString &word) = 0;          // bu oturum boyunca
    virtual void add(const QString &word) = 0;             // kullanıcı sözlüğüne
};

bool available();                                          // sistem denetleyicisi var mı
QStringList languages();                                   // ör. "tr-TR", "en-US"
std::unique_ptr<Checker> create(const QString &language);  // yoksa nullptr
// Verilen kelimeleri doğru sayan basit denetleyici (büyük/küçük harf duyarsız, Türkçe i/İ kurallı)
std::unique_ptr<Checker> createWordList(const QSet<QString> &words);

enum class Where { Annotation, Field };
struct Issue {
    int page = -1;
    int id = 0;                    // açıklama ya da alan (widget) kimliği
    Where where = Where::Annotation;
    QString name;                  // alan adı / açıklama türü
    QString text;                  // metnin tamamı
    int start = 0, length = 0;
    QString word() const { return text.mid(start, length); }
};

// Açıklama metinlerini ve metin alanı değerlerini tarar
QList<Issue> scanDocument(const Document &doc, Checker &checker, const QList<int> &pages = {});
// Yanlış kelimeyi değiştirir (açıklama içeriği ya da alan değeri)
void replaceWord(Document &doc, const Issue &issue, const QString &replacement);

} // namespace spell
} // namespace pa
