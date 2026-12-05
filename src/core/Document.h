#pragma once
// Açık bir PDF belgesi. MuPDF'in C arayüzünü saran, Qt türleriyle konuşan sınıf.
//
// Koordinatlar: Tüm dikdörtgen ve noktalar MuPDF'in "sayfa uzayında"dır:
// punto cinsinden, sol üst köşe başlangıçlı ve sayfa döndürmesi UYGULANMIŞ
// (ekranda görüldüğü gibi). MuPDF bu dönüşümü kendisi yapar.
//
// Geri al / yinele: MuPDF journal mekanizması kullanılır. Her değişiklik
// edit("Ad", [&]{ ... }) içinde yapılır; tek bir geri alma adımı olur ve yalnızca
// değişen nesneler kaydedilir (belgenin tam kopyası tutulmaz).

#include <QImage>
#include <QList>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

#include "core/MuContext.h"

namespace pa {

struct OutlineItem {
    int level = 1;      // 1 = en üst düzey
    QString title;
    int page = 0;       // sıfır tabanlı, -1 = hedef yok
};

struct LinkInfo {
    QString uri;        // dış bağlantı (http, mailto...) ise dolu
    int page = -1;      // belge içi hedef sayfa
    QRectF rect;
};

struct SearchHit {
    int page;
    QRectF rect;
};

struct SaveOptions {
    bool garbage = true;          // kullanılmayan nesneleri temizle
    bool compress = true;
    bool incremental = false;     // dijital imzaları korumak için
    bool linearize = false;       // hızlı web görüntüleme
    // Şifreleme: Keep = mevcut durumu koru
    enum class Encrypt { Keep, None, Aes256 } encrypt = Encrypt::Keep;
    QString userPassword, ownerPassword;
    int permissions = -1;         // PDF_PERM_* bitleri
};

class Document {
public:
    Document();
    ~Document();
    Document(const Document &) = delete;
    Document &operator=(const Document &) = delete;

    // ---- dosya ----
    // Şifreliyse needsPassword() true olur; authenticate() ile açılır.
    void open(const QString &path);
    bool needsPassword() const { return m_needsPassword; }
    bool authenticate(const QString &password);
    void createNew(int pages = 1, QSizeF size = QSizeF(595.28, 841.89));
    // Geçici kopyalar için: geri al geçmişi tutulmaz (open/createNew'dan önce çağrılır)
    void setJournalEnabled(bool on) { m_journal = on; }
    void openFromBuffer(const QByteArray &data, const QString &suggestedName);
    void save(const QString &path, const SaveOptions &opt = {});
    QByteArray toBytes(const SaveOptions &opt = {}) const;
    bool canSaveIncrementally() const;

    bool isOpen() const { return m_doc != nullptr; }
    bool isPdf() const { return m_pdf != nullptr; }
    bool isEncrypted() const;
    QString path() const { return m_path; }
    void setPath(const QString &p) { m_path = p; }
    bool modified() const { return m_modified; }
    void setModified(bool m) { m_modified = m; }
    // Her değişiklikte artar; görünüm önbellekleri buna bakar.
    quint64 revision() const { return m_revision; }

    // ---- değişiklik ve geçmiş ----
    void edit(const char *name, const std::function<void()> &fn);
    // Geçici çalışma alanı: fn içinde belgeye eklenen nesneler (ör. analiz için geçici akış) atılır,
    // geçmişe ve değişiklik durumuna işlenmez. edit() içinde çağrılmamalıdır.
    void scratch(const std::function<void()> &fn) const;
    bool journaled() const { return m_journal; }
    bool canUndo() const;
    bool canRedo() const;
    QString undoName() const;
    QString redoName() const;
    void undo();
    void redo();

    // ---- sayfalar ----
    int pageCount() const;
    QSizeF pageSize(int page) const;       // görünen (döndürülmüş) boyut
    int pageRotation(int page) const;
    QImage render(int page, double scale, bool annots = true, bool invert = false,
                  const QRectF &clip = QRectF()) const;
    QString pageText(int page) const;
    QString textInRect(int page, const QRectF &rect) const;
    // Okuma sırasına göre a noktasından b noktasına metin seçimi (kelime işlemcideki gibi)
    QList<QRectF> selectionQuads(int page, QPointF a, QPointF b) const;
    QString selectionText(int page, QPointF a, QPointF b) const;
    QList<QRectF> search(int page, const QString &needle) const;
    QList<SearchHit> searchAll(const QString &needle) const;

    QList<LinkInfo> links(int page) const;
    bool linkAt(int page, const QPointF &pos, LinkInfo &out) const;

    // ---- meta veri ----
    QString metadata(const char *key) const;   // ör. FZ_META_INFO_TITLE
    void setMetadata(const char *key, const QString &value);
    QString pdfVersion() const;

    // ---- yer imleri ----
    std::vector<OutlineItem> outline() const;
    void setOutline(const std::vector<OutlineItem> &items);

    // ---- düşük düzey erişim (işlem modülleri için) ----
    fz_context *context() const { return pa::ctx(); }
    fz_document *fz() const { return m_doc; }
    pdf_document *pdf() const { return m_pdf; }
    void requirePdf() const;
    void bump();

private:
    void close();
    void afterOpen();
    QByteArray rawBytes() const;                       // belgeyi olduğu gibi (şifreleme korunarak) yazar
    void saveDirect(const QString &path, const SaveOptions &opt);
    bool isSaveStep(int step) const;
    QString m_password;                                 // açarken kullanılan parola (kopyalar için)
    bool m_journal = true;                              // geçici kopyalarda kapalı

    fz_document *m_doc = nullptr;
    pdf_document *m_pdf = nullptr;
    QString m_path;
    bool m_needsPassword = false;
    bool m_modified = false;
    quint64 m_revision = 1;
    mutable std::vector<QSizeF> m_sizeCache;
    // metin seçimi için son sayfanın yapılandırılmış metni (sürükleme sırasında tekrar tekrar kullanılır)
    fz_stext_page *stext(int page) const;
    mutable fz_stext_page *m_stext = nullptr;
    mutable int m_stextPage = -1;
    mutable quint64 m_stextRevision = 0;
};

// QString <-> UTF-8 yardımcıları
QByteArray utf8(const QString &s);

} // namespace pa
