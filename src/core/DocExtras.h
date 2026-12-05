#pragma once
// Belge düzeyi ekler: dosya ekleri, katmanlar (isteğe bağlı içerik) ve belge JavaScript'leri.

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>

namespace pa {
class Document;

// ---------------------------------------------------------------- ekler
namespace attach {

struct Attachment {
    QString name, mime, description;
    qint64 size = 0;
    QDateTime modified;
    int page = -1;          // >= 0: bu sayfadaki dosya eki yorumu
    int annotId = 0;        // yorum nesne numarası (page >= 0 ise)
};

QList<Attachment> list(const Document &doc);
void extract(const Document &doc, const Attachment &a, const QString &path);
QByteArray data(const Document &doc, const Attachment &a);
// Belgeye (Names/EmbeddedFiles) dosya ekler; aynı ad varsa değiştirir
void add(Document &doc, const QString &filePath, const QString &description = {});
void remove(Document &doc, const Attachment &a);

} // namespace attach

// ---------------------------------------------------------------- katmanlar
namespace layers {

struct Layer {
    int ui = -1;            // yapılandırma arayüz indeksi
    QString name;
    int depth = 0;
    bool checkable = true;  // false: yalnız başlık
    bool visible = true;
    bool locked = false;
};

QList<Layer> list(const Document &doc);
// Görünürlüğü değiştirir; kalıcı yapar (varsayılan yapılandırma olarak yazılır)
void setVisible(Document &doc, int ui, bool visible);
void showAll(Document &doc);
void hideAll(Document &doc);
int count(const Document &doc);

} // namespace layers

// ---------------------------------------------------------------- belge betikleri
namespace docjs {

struct Script {
    enum Trigger { Document, OpenAction, BeforeClose, BeforeSave, AfterSave, BeforePrint, AfterPrint } trigger = Document;
    QString name;           // Document için ad
    QString code;
};
QString triggerName(Script::Trigger t);

QList<Script> list(const Document &doc);
// Aynı tetikleyici ve ada sahip betiği günceller ya da ekler
void set(Document &doc, const Script &s);
void remove(Document &doc, const Script &s);

} // namespace docjs
} // namespace pa
