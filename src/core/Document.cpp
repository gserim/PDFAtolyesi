#include "core/Document.h"

#include <QDir>
#include <QFile>
#include <QThread>
#include <QFileInfo>
#include <cmath>
#include <cstring>

namespace pa {

QByteArray utf8(const QString &s) { return s.toUtf8(); }

Document::Document() = default;

Document::~Document() { close(); }

void Document::close()
{
    if (m_doc)
        fz_drop_document(ctx(), m_doc);
    m_doc = nullptr;
    m_pdf = nullptr;
    m_sizeCache.clear();
    if (m_stext)
        fz_drop_stext_page(ctx(), m_stext);
    m_stext = nullptr;
    m_stextPage = -1;
}

// Journal (geri al/yinele) nesneleri geri sardığında MuPDF'in yazı tipi/renk uzayı önbelleği
// artık var olmayan nesneleri gösterebilir; önbelleği boşalt.
static void kaynakOnbelleginiSifirla(pdf_document *p)
{
    if (!p)
        return;
    pdf_drop_resource_tables(ctx(), p);
    p->resources.fonts = nullptr;
    p->resources.colorspaces = nullptr;
}

void Document::bump()
{
    ++m_revision;
    m_sizeCache.clear();
}

void Document::requirePdf() const
{
    if (!m_pdf)
        throw MuError("Bu işlem yalnızca PDF belgelerinde yapılabilir.");
}

// ---------------------------------------------------------------- dosya

namespace {

// PDF olmayan bir belgeyi (resim, XPS, EPUB...) PDF'ye çevirir.
fz_buffer *pdfeCevir(fz_context *c, fz_document *kaynak)
{
    fz_buffer *buf = nullptr;
    fz_document_writer *yazici = nullptr;
    fz_page *sayfa = nullptr;
    try {
        muCall(c, [&] {
            buf = fz_new_buffer(c, 1 << 16);
            yazici = fz_new_document_writer_with_buffer(c, buf, "pdf", "compress");
            int n = fz_count_pages(c, kaynak);
            for (int i = 0; i < n; ++i) {
                sayfa = fz_load_page(c, kaynak, i);
                fz_rect sinir = fz_bound_page(c, sayfa);
                fz_device *dev = fz_begin_page(c, yazici, sinir);
                fz_run_page(c, sayfa, dev, fz_identity, nullptr);
                fz_end_page(c, yazici);
                fz_drop_page(c, sayfa);
                sayfa = nullptr;
            }
            fz_close_document_writer(c, yazici);
        });
    } catch (...) {
        fz_drop_page(c, sayfa);
        fz_drop_document_writer(c, yazici);
        fz_drop_buffer(c, buf);
        throw;
    }
    fz_drop_document_writer(c, yazici);
    return buf;
}

} // namespace

void Document::open(const QString &path)
{
    close();
    fz_context *c = ctx();
    QByteArray yol = utf8(QFileInfo(path).absoluteFilePath());
    fz_document *d = nullptr;
    // Dosyayı belleğe alarak aç: Windows'ta açık dosya kilitlenir ve aynı yola kaydetme / yeniden yazma
    // ("Dosya yazılamadı. Başka bir programda açık olabilir.") başarısız olur.
    QByteArray tum;
    {
        QFile f(QFileInfo(path).absoluteFilePath());
        if (f.open(QIODevice::ReadOnly))
            tum = f.readAll();
    }
    if (!tum.isEmpty()) {
        fz_buffer *b = nullptr;
        fz_var(b);
        muCall(c, [&] {
            fz_try(c) {
                b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(tum.constData()), size_t(tum.size()));
                d = fz_open_document_with_buffer(c, yol.constData(), b);
            }
            fz_always(c) {
                fz_drop_buffer(c, b);
            }
            fz_catch(c) {
                fz_rethrow(c);
            }
        });
        tum.clear();
        tum.squeeze();
    } else {
        muCall(c, [&] { d = fz_open_document(c, yol.constData()); });
    }

    if (!pdf_specifics(c, d)) {
        // PDF değil: açmadan önce PDF'ye çevir (düzenlenebilmesi için)
        int sifreli = 0;
        muCall(c, [&] { sifreli = fz_needs_password(c, d); });
        if (sifreli) {
            fz_drop_document(c, d);
            throw MuError("Parolalı PDF dışı belgeler desteklenmiyor.");
        }
        fz_buffer *buf = nullptr;
        try {
            buf = pdfeCevir(c, d);
        } catch (...) {
            fz_drop_document(c, d);
            throw;
        }
        fz_drop_document(c, d);
        d = nullptr;
        try {
            muCall(c, [&] { d = fz_open_document_with_buffer(c, "application/pdf", buf); });
        } catch (...) {
            fz_drop_buffer(c, buf);
            throw;
        }
        fz_drop_buffer(c, buf);
        m_doc = d;
        QFileInfo fi(path);
        m_path = fi.absolutePath() + "/" + fi.completeBaseName() + ".pdf";
        m_modified = true;
        m_needsPassword = false;
        afterOpen();
        return;
    }

    m_doc = d;
    m_path = QFileInfo(path).absoluteFilePath();
    m_modified = false;
    muCall(c, [&] { m_needsPassword = fz_needs_password(c, d); });
    if (!m_needsPassword)
        afterOpen();
}

bool Document::authenticate(const QString &password)
{
    if (!m_doc)
        return false;
    QByteArray p = utf8(password);
    int ok = 0;
    muCall([&] { ok = fz_authenticate_password(ctx(), m_doc, p.constData()); });
    if (ok) {
        m_needsPassword = false;
        m_password = password;
        afterOpen();
    }
    return ok;
}

void Document::afterOpen()
{
    fz_context *c = ctx();
    m_pdf = pdf_specifics(c, m_doc);
    if (m_pdf && m_journal)
        muCall(c, [&] { pdf_enable_journal(c, m_pdf); });
    bump();
}

void Document::createNew(int pages, QSizeF size)
{
    close();
    fz_context *c = ctx();
    pdf_document *p = nullptr;
    muCall(c, [&] {
        p = pdf_create_document(c);
        fz_rect kutu = fz_make_rect(0, 0, float(size.width()), float(size.height()));
        for (int i = 0; i < pages; ++i) {
            pdf_obj *kaynaklar = pdf_new_dict(c, p, 1);
            fz_buffer *icerik = fz_new_buffer(c, 0);
            pdf_obj *sayfa = pdf_add_page(c, p, kutu, 0, kaynaklar, icerik);
            pdf_insert_page(c, p, -1, sayfa);
            pdf_drop_obj(c, sayfa);
            pdf_drop_obj(c, kaynaklar);
            fz_drop_buffer(c, icerik);
        }
    });
    m_doc = &p->super;
    m_path.clear();
    m_modified = true;
    m_needsPassword = false;
    afterOpen();
}

void Document::openFromBuffer(const QByteArray &data, const QString &suggestedName)
{
    close();
    fz_context *c = ctx();
    fz_buffer *buf = nullptr;
    fz_document *d = nullptr;
    QByteArray tur = utf8(QFileInfo(suggestedName).suffix().isEmpty() ? QStringLiteral("pdf")
                                                                       : QFileInfo(suggestedName).suffix());
    try {
        muCall(c, [&] {
            buf = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(data.constData()),
                                                 size_t(data.size()));
            d = fz_open_document_with_buffer(c, tur.constData(), buf);
        });
    } catch (...) {
        fz_drop_buffer(c, buf);
        throw;
    }
    fz_drop_buffer(c, buf);
    m_doc = d;
    m_path = suggestedName;
    m_modified = false;
    muCall(c, [&] { m_needsPassword = fz_needs_password(c, d); });
    if (!m_needsPassword)
        afterOpen();
}

namespace {

pdf_write_options yazmaAyarlari(const SaveOptions &o, QByteArray &upw, QByteArray &opw)
{
    pdf_write_options w = pdf_default_write_options;
    w.do_garbage = o.incremental ? 0 : (o.garbage ? 3 : 0);
    w.do_compress = o.compress ? 1 : 0;
    w.do_compress_images = o.compress ? 1 : 0;
    w.do_compress_fonts = o.compress ? 1 : 0;
    w.do_incremental = o.incremental ? 1 : 0;
    w.do_linear = (o.linearize && !o.incremental) ? 1 : 0;
    // MuPDF 1.26: yeni şifreleme + nesne akışı birlikte bozuk dosya üretebiliyor
    w.do_use_objstms = (o.incremental || o.linearize || o.encrypt == SaveOptions::Encrypt::Aes256) ? 0 : 1;
    switch (o.encrypt) {
    case SaveOptions::Encrypt::Keep: w.do_encrypt = PDF_ENCRYPT_KEEP; break;
    case SaveOptions::Encrypt::None: w.do_encrypt = PDF_ENCRYPT_NONE; break;
    case SaveOptions::Encrypt::Aes256:
        w.do_encrypt = PDF_ENCRYPT_AES_256;
        upw = utf8(o.userPassword);
        opw = utf8(o.ownerPassword.isEmpty() ? o.userPassword : o.ownerPassword);
        fz_strlcpy(w.upwd_utf8, upw.constData(), sizeof w.upwd_utf8);
        fz_strlcpy(w.opwd_utf8, opw.constData(), sizeof w.opwd_utf8);
        w.permissions = o.permissions;
        break;
    }
    return w;
}

} // namespace

QByteArray Document::rawBytes() const
{
    // Canlı belgeye en az dokunan yazım: çöp toplama / nesne akışı / yeni şifreleme yok.
    requirePdf();
    fz_context *c = ctx();
    fz_buffer *buf = nullptr;
    fz_output *out = nullptr;
    pdf_write_options w = pdf_default_write_options;
    w.do_encrypt = PDF_ENCRYPT_KEEP;
    w.dont_regenerate_id = 1;
    try {
        muCall(c, [&] {
            buf = fz_new_buffer(c, 1 << 20);
            out = fz_new_output_with_buffer(c, buf);
            pdf_write_document(c, m_pdf, out, &w);
            fz_close_output(c, out);
        });
    } catch (...) {
        fz_drop_output(c, out);
        fz_drop_buffer(c, buf);
        throw;
    }
    fz_drop_output(c, out);
    unsigned char *veri = nullptr;
    size_t uz = fz_buffer_storage(c, buf, &veri);
    QByteArray sonuc(reinterpret_cast<const char *>(veri), qsizetype(uz));
    fz_drop_buffer(c, buf);
    return sonuc;
}

void Document::save(const QString &path, const SaveOptions &opt)
{
    requirePdf();
    if (opt.incremental && !m_path.isEmpty() && QFile::exists(m_path) && canSaveIncrementally()) {
        saveDirect(path, opt);
        return;
    }
    // MuPDF'te aynı canlı belgeyi farklı seçeneklerle art arda yazmak nesne akışlarını
    // bozabiliyor. Bu yüzden belge önce olduğu gibi belleğe yazılır, geçici bir kopya
    // açılır ve asıl kayıt (çöp toplama, sıkıştırma, şifreleme) o kopyadan yapılır.
    Document kopya;
    kopya.setJournalEnabled(false);
    kopya.openFromBuffer(rawBytes(), QStringLiteral("kopya.pdf"));
    if (kopya.needsPassword() && !kopya.authenticate(m_password))
        throw MuError("Şifreli belge kopyalanamadı.");
    SaveOptions o = opt;
    o.incremental = false;
    kopya.m_path.clear();
    kopya.saveDirect(path, o);
    m_path = QFileInfo(path).absoluteFilePath();
    m_modified = false;
}

void Document::saveDirect(const QString &path, const SaveOptions &opt)
{
    requirePdf();
    fz_context *c = ctx();
    const QString hedef = QFileInfo(path).absoluteFilePath();
    const QString gecici = hedef + QStringLiteral(".pa-tmp");
    QFile::remove(gecici);

    SaveOptions o = opt;
    if (o.incremental) {
        // Artımlı kayıt dosyanın sonuna ekler: önce orijinali kopyala.
        if (m_path.isEmpty() || !QFile::exists(m_path) || !canSaveIncrementally())
            o.incremental = false;
        else if (!QFile::copy(m_path, gecici))
            throw MuError("Geçici dosya oluşturulamadı.");
    }
    QByteArray upw, opw, yol = utf8(gecici);
    pdf_write_options w = yazmaAyarlari(o, upw, opw);
    if (o.encrypt == SaveOptions::Encrypt::Keep && isEncrypted())
        w.do_use_objstms = 0;
    try {
        muCall(c, [&] { pdf_save_document(c, m_pdf, yol.constData(), &w); });
    } catch (...) {
        QFile::remove(gecici);
        throw;
    }
    // Windows'ta virüs tarayıcısı / dizinleyici yeni yazılan dosyayı kısa süre tutabilir: birkaç kez dene.
    QString hataAyrinti;
    bool tamam = false;
    for (int deneme = 0; deneme < 25 && !tamam; ++deneme) {
        if (deneme > 0)
            QThread::msleep(120);
        if (QFile::exists(hedef) && !QFile::remove(hedef))
            continue;
        QFile f(gecici);
        tamam = f.rename(hedef);
        if (!tamam)
            hataAyrinti = f.errorString();
    }
    if (!tamam) {
        // son çare: üzerine kopyala
        QFile::remove(hedef);
        tamam = QFile::copy(gecici, hedef);
        if (tamam)
            QFile::remove(gecici);
    }
    if (!tamam) {
        QFile::remove(gecici);
        throw MuError(("Dosya yazılamadı. Başka bir programda açık olabilir: " + QDir::toNativeSeparators(hedef) +
                       (hataAyrinti.isEmpty() ? QString() : " (" + hataAyrinti + ")")).toStdString());
    }
    m_path = hedef;
    m_modified = false;
}

QByteArray Document::toBytes(const SaveOptions &opt) const
{
    requirePdf();
    QByteArray ham = rawBytes();
    const bool sade = opt.encrypt == SaveOptions::Encrypt::Keep && !opt.garbage && !opt.linearize;
    if (sade)
        return ham;
    Document kopya;
    kopya.setJournalEnabled(false);
    kopya.openFromBuffer(ham, QStringLiteral("kopya.pdf"));
    if (kopya.needsPassword() && !kopya.authenticate(m_password))
        throw MuError("Şifreli belge kopyalanamadı.");
    fz_context *c = ctx();
    fz_buffer *buf = nullptr;
    fz_output *out = nullptr;
    SaveOptions o = opt;
    o.incremental = false;
    QByteArray upw, opw;
    pdf_write_options w = yazmaAyarlari(o, upw, opw);
    try {
        muCall(c, [&] {
            buf = fz_new_buffer(c, 1 << 20);
            out = fz_new_output_with_buffer(c, buf);
            pdf_write_document(c, kopya.m_pdf, out, &w);
            fz_close_output(c, out);
        });
    } catch (...) {
        fz_drop_output(c, out);
        fz_drop_buffer(c, buf);
        throw;
    }
    fz_drop_output(c, out);
    unsigned char *veri = nullptr;
    size_t uz = fz_buffer_storage(c, buf, &veri);
    QByteArray sonuc(reinterpret_cast<const char *>(veri), qsizetype(uz));
    fz_drop_buffer(c, buf);
    return sonuc;
}

bool Document::canSaveIncrementally() const
{
    if (!m_pdf)
        return false;
    int ok = 0;
    try {
        muCall([&] { ok = pdf_can_be_saved_incrementally(ctx(), m_pdf); });
    } catch (const MuError &) {
        return false;
    }
    return ok;
}

bool Document::isEncrypted() const
{
    QString s = metadata(FZ_META_ENCRYPTION);
    return !s.isEmpty() && s != QLatin1String("None");
}

// ---------------------------------------------------------------- geçmiş

void Document::edit(const char *name, const std::function<void()> &fn)
{
    requirePdf();
    fz_context *c = ctx();
    if (!m_journal) {
        fn();
        m_modified = true;
        bump();
        return;
    }
    muCall(c, [&] { pdf_begin_operation(c, m_pdf, name); });
    try {
        fn();
    } catch (...) {
        try {
            muCall(c, [&] { pdf_abandon_operation(c, m_pdf); });
        } catch (...) {
        }
        kaynakOnbelleginiSifirla(m_pdf);
        bump();
        throw;
    }
    muCall(c, [&] { pdf_end_operation(c, m_pdf); });
    m_modified = true;
    bump();
}

void Document::scratch(const std::function<void()> &fn) const
{
    requirePdf();
    fz_context *c = ctx();
    if (!m_journal) {
        fn();
        return;
    }
    muCall(c, [&] { pdf_begin_operation(c, m_pdf, "scratch"); });
    try {
        fn();
    } catch (...) {
        try {
            muCall(c, [&] { pdf_abandon_operation(c, m_pdf); });
        } catch (...) {
        }
        throw;
    }
    muCall(c, [&] { pdf_abandon_operation(c, m_pdf); });
}

// MuPDF her kayıtta journal'a "Save document" adımı ekler; kullanıcıya gösterilmez.
bool Document::isSaveStep(int step) const
{
    const char *ad = nullptr;
    muCall([&] { ad = pdf_undoredo_step(ctx(), m_pdf, step); });
    return ad && std::strcmp(ad, "Save document") == 0;
}

namespace {
struct Konum {
    int konum, adim;
};
Konum konumAl(pdf_document *p)
{
    Konum k{0, 0};
    muCall([&] { k.konum = pdf_undoredo_state(ctx(), p, &k.adim); });
    return k;
}
} // namespace

bool Document::canUndo() const
{
    if (!m_pdf)
        return false;
    Konum k = konumAl(m_pdf);
    for (int i = k.konum - 1; i >= 0; --i)
        if (!isSaveStep(i))
            return true;
    return false;
}

bool Document::canRedo() const
{
    if (!m_pdf)
        return false;
    Konum k = konumAl(m_pdf);
    for (int i = k.konum; i < k.adim; ++i)
        if (!isSaveStep(i))
            return true;
    return false;
}

QString Document::undoName() const
{
    if (!m_pdf)
        return {};
    Konum k = konumAl(m_pdf);
    for (int i = k.konum - 1; i >= 0; --i)
        if (!isSaveStep(i)) {
            const char *ad = nullptr;
            muCall([&] { ad = pdf_undoredo_step(ctx(), m_pdf, i); });
            return QString::fromUtf8(ad ? ad : "");
        }
    return {};
}

QString Document::redoName() const
{
    if (!m_pdf)
        return {};
    Konum k = konumAl(m_pdf);
    for (int i = k.konum; i < k.adim; ++i)
        if (!isSaveStep(i)) {
            const char *ad = nullptr;
            muCall([&] { ad = pdf_undoredo_step(ctx(), m_pdf, i); });
            return QString::fromUtf8(ad ? ad : "");
        }
    return {};
}

void Document::undo()
{
    if (!canUndo())
        return;
    // önce üstteki kayıt adımlarını, sonra bir gerçek adımı geri al
    while (true) {
        Konum k = konumAl(m_pdf);
        bool kayit = isSaveStep(k.konum - 1);
        muCall([&] { pdf_undo(ctx(), m_pdf); });
        if (!kayit)
            break;
    }
    kaynakOnbelleginiSifirla(m_pdf);
    m_modified = true;
    bump();
}

void Document::redo()
{
    if (!canRedo())
        return;
    while (true) {
        Konum k = konumAl(m_pdf);
        bool kayit = isSaveStep(k.konum);
        muCall([&] { pdf_redo(ctx(), m_pdf); });
        if (!kayit)
            break;
    }
    kaynakOnbelleginiSifirla(m_pdf);
    m_modified = true;
    bump();
}

// ---------------------------------------------------------------- sayfalar

int Document::pageCount() const
{
    if (!m_doc)
        return 0;
    int n = 0;
    muCall([&] { n = fz_count_pages(ctx(), m_doc); });
    return n;
}

QSizeF Document::pageSize(int page) const
{
    int n = pageCount();
    if (int(m_sizeCache.size()) != n)
        m_sizeCache.assign(size_t(n), QSizeF());
    if (page < 0 || page >= n)
        return {};
    QSizeF &s = m_sizeCache[size_t(page)];
    if (s.isEmpty()) {
        fz_context *c = ctx();
        fz_page *p = nullptr;
        fz_rect r;
        try {
            muCall(c, [&] {
                p = fz_load_page(c, m_doc, page);
                r = fz_bound_page(c, p);
            });
        } catch (...) {
            fz_drop_page(c, p);
            throw;
        }
        fz_drop_page(c, p);
        s = QSizeF(r.x1 - r.x0, r.y1 - r.y0);
    }
    return s;
}

int Document::pageRotation(int page) const
{
    if (!m_pdf)
        return 0;
    int rot = 0;
    muCall([&] {
        pdf_obj *o = pdf_lookup_page_obj(ctx(), m_pdf, page);
        rot = pdf_to_int(ctx(), pdf_dict_get_inheritable(ctx(), o, PDF_NAME(Rotate)));
    });
    return ((rot % 360) + 360) % 360;
}

QImage Document::render(int page, double scale, bool annots, bool invert, const QRectF &clip) const
{
    fz_context *c = ctx();
    fz_page *p = nullptr;
    fz_pixmap *pix = nullptr;
    fz_device *dev = nullptr;
    const bool kirp = clip.isValid() && !clip.isEmpty();
    const fz_rect alan = fz_make_rect(float(clip.left()), float(clip.top()), float(clip.right()), float(clip.bottom()));
    try {
        muCall(c, [&] {
            p = fz_load_page(c, m_doc, page);
            fz_matrix ctm = fz_scale(float(scale), float(scale));
            fz_rect sinir = kirp ? alan : fz_bound_page(c, p);
            fz_irect kutu = fz_round_rect(fz_transform_rect(sinir, ctm));
            pix = fz_new_pixmap_with_bbox(c, fz_device_rgb(c), kutu, nullptr, 0);
            fz_clear_pixmap_with_value(c, pix, 255);
            dev = fz_new_draw_device(c, fz_identity, pix);
            fz_run_page_contents(c, p, dev, ctm, nullptr);
            if (annots) {
                fz_run_page_annots(c, p, dev, ctm, nullptr);
                fz_run_page_widgets(c, p, dev, ctm, nullptr);
            }
            fz_close_device(c, dev);
            if (invert)
                fz_invert_pixmap(c, pix);
        });
    } catch (...) {
        fz_drop_device(c, dev);
        fz_drop_pixmap(c, pix);
        fz_drop_page(c, p);
        throw;
    }
    fz_drop_device(c, dev);
    fz_drop_page(c, p);
    const int w = fz_pixmap_width(c, pix), h = fz_pixmap_height(c, pix);
    QImage img(fz_pixmap_samples(c, pix), w, h, int(fz_pixmap_stride(c, pix)), QImage::Format_RGB888);
    QImage kopya = img.copy();
    fz_drop_pixmap(c, pix);
    return kopya;
}

QString Document::pageText(int page) const
{
    fz_context *c = ctx();
    fz_buffer *buf = nullptr;
    try {
        muCall(c, [&] { buf = fz_new_buffer_from_page_number(c, m_doc, page, nullptr); });
    } catch (...) {
        fz_drop_buffer(c, buf);
        throw;
    }
    unsigned char *veri = nullptr;
    size_t uz = fz_buffer_storage(c, buf, &veri);
    QString s = QString::fromUtf8(reinterpret_cast<const char *>(veri), qsizetype(uz));
    fz_drop_buffer(c, buf);
    return s;
}

QString Document::textInRect(int page, const QRectF &rect) const
{
    fz_context *c = ctx();
    fz_page *p = nullptr;
    fz_stext_page *st = nullptr;
    char *metin = nullptr;
    const fz_rect alan = fz_make_rect(float(rect.left()), float(rect.top()), float(rect.right()), float(rect.bottom()));
    try {
        muCall(c, [&] {
            p = fz_load_page(c, m_doc, page);
            st = fz_new_stext_page_from_page(c, p, nullptr);
            metin = fz_copy_rectangle(c, st, alan, 0);
        });
    } catch (...) {
        fz_drop_stext_page(c, st);
        fz_drop_page(c, p);
        throw;
    }
    QString s = QString::fromUtf8(metin ? metin : "");
    fz_free(c, metin);
    fz_drop_stext_page(c, st);
    fz_drop_page(c, p);
    return s.trimmed();
}

fz_stext_page *Document::stext(int page) const
{
    if (m_stext && m_stextPage == page && m_stextRevision == m_revision)
        return m_stext;
    fz_context *c = ctx();
    if (m_stext)
        fz_drop_stext_page(c, m_stext);
    m_stext = nullptr;
    fz_page *p = nullptr;
    fz_stext_page *st = nullptr;
    try {
        muCall(c, [&] {
            p = fz_load_page(c, m_doc, page);
            st = fz_new_stext_page_from_page(c, p, nullptr);
        });
    } catch (...) {
        fz_drop_page(c, p);
        throw;
    }
    fz_drop_page(c, p);
    m_stext = st;
    m_stextPage = page;
    m_stextRevision = m_revision;
    return st;
}

QList<QRectF> Document::selectionQuads(int page, QPointF a, QPointF b) const
{
    QList<QRectF> sonuc;
    fz_stext_page *st = stext(page);
    constexpr int MAKS = 1000;
    std::vector<fz_quad> dortgenler(MAKS);
    fz_quad *dortgen = dortgenler.data();
    int n = 0;
    const fz_point pa_ = fz_make_point(float(a.x()), float(a.y()));
    const fz_point pb_ = fz_make_point(float(b.x()), float(b.y()));
    muCall([&] { n = fz_highlight_selection(ctx(), st, pa_, pb_, dortgen, MAKS); });
    for (int i = 0; i < n; ++i) {
        fz_rect r = fz_rect_from_quad(dortgen[i]);
        sonuc.append(QRectF(QPointF(r.x0, r.y0), QPointF(r.x1, r.y1)));
    }
    return sonuc;
}

QString Document::selectionText(int page, QPointF a, QPointF b) const
{
    fz_stext_page *st = stext(page);
    char *metin = nullptr;
    const fz_point pa_ = fz_make_point(float(a.x()), float(a.y()));
    const fz_point pb_ = fz_make_point(float(b.x()), float(b.y()));
#ifdef Q_OS_WIN
    const int crlf = 1;
#else
    const int crlf = 0;
#endif
    muCall([&] { metin = fz_copy_selection(ctx(), st, pa_, pb_, crlf); });
    QString s = QString::fromUtf8(metin ? metin : "");
    fz_free(ctx(), metin);
    return s;
}

QList<QRectF> Document::search(int page, const QString &needle) const
{
    QList<QRectF> sonuc;
    if (needle.isEmpty())
        return sonuc;
    constexpr int MAKS = 512;
    fz_quad bulunan[MAKS];
    int isaret[MAKS];
    int n = 0;
    QByteArray aranan = utf8(needle);
    fz_context *c = ctx();
    fz_page *p = nullptr;
    try {
        muCall(c, [&] {
            p = fz_load_page(c, m_doc, page);
            n = fz_search_page(c, p, aranan.constData(), isaret, bulunan, MAKS);
        });
    } catch (...) {
        fz_drop_page(c, p);
        throw;
    }
    fz_drop_page(c, p);
    for (int i = 0; i < n; ++i) {
        fz_rect r = fz_rect_from_quad(bulunan[i]);
        sonuc.append(QRectF(QPointF(r.x0, r.y0), QPointF(r.x1, r.y1)));
    }
    return sonuc;
}

QList<SearchHit> Document::searchAll(const QString &needle) const
{
    QList<SearchHit> sonuc;
    const int n = pageCount();
    for (int i = 0; i < n; ++i)
        for (const QRectF &r : search(i, needle))
            sonuc.append({i, r});
    return sonuc;
}

QList<LinkInfo> Document::links(int page) const
{
    QList<LinkInfo> sonuc;
    fz_context *c = ctx();
    fz_page *p = nullptr;
    fz_link *bag = nullptr;
    try {
        muCall(c, [&] {
            p = fz_load_page(c, m_doc, page);
            bag = fz_load_links(c, p);
        });
    } catch (...) {
        fz_drop_page(c, p);
        throw;
    }
    for (fz_link *l = bag; l; l = l->next) {
        LinkInfo li;
        li.rect = QRectF(QPointF(l->rect.x0, l->rect.y0), QPointF(l->rect.x1, l->rect.y1));
        const char *uri = l->uri;
        if (uri && fz_is_external_link(c, uri)) {
            li.uri = QString::fromUtf8(uri);
        } else if (uri) {
            int hedef = -1;
            try {
                muCall(c, [&] {
                    float x, y;
                    fz_location loc = fz_resolve_link(c, m_doc, uri, &x, &y);
                    hedef = fz_page_number_from_location(c, m_doc, loc);
                });
            } catch (const MuError &) {
                hedef = -1;
            }
            li.page = hedef;
        }
        sonuc.append(li);
    }
    fz_drop_link(c, bag);
    fz_drop_page(c, p);
    return sonuc;
}

bool Document::linkAt(int page, const QPointF &pos, LinkInfo &out) const
{
    for (const LinkInfo &l : links(page))
        if (l.rect.contains(pos) && (!l.uri.isEmpty() || l.page >= 0)) {
            out = l;
            return true;
        }
    return false;
}

// ---------------------------------------------------------------- meta veri

QString Document::metadata(const char *key) const
{
    if (!m_doc)
        return {};
    char buf[2048] = {0};
    int n = -1;
    muCall([&] { n = fz_lookup_metadata(ctx(), m_doc, key, buf, sizeof buf); });
    return n < 0 ? QString() : QString::fromUtf8(buf);
}

void Document::setMetadata(const char *key, const QString &value)
{
    QByteArray d = utf8(value);
    muCall([&] { fz_set_metadata(ctx(), m_doc, key, d.constData()); });
}

QString Document::pdfVersion() const { return metadata(FZ_META_FORMAT); }

} // namespace pa
