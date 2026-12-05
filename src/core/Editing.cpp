#include "core/Editing.h"

#include <QHash>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <memory>

#include "core/Annotations.h"
#include "core/PageMarks.h"

namespace pa::edit {

namespace {

inline fz_context *C() { return ctx(); }
inline fz_rect fr(const QRectF &r) { return fz_make_rect(float(r.left()), float(r.top()), float(r.right()), float(r.bottom())); }
inline QRectF qr(const fz_rect &r) { return QRectF(QPointF(r.x0, r.y0), QPointF(r.x1, r.y1)); }

struct Sayfa {
    pdf_page *p = nullptr;
    Sayfa(const Document &d, int n)
    {
        d.requirePdf();
        if (n < 0 || n >= d.pageCount())
            throw MuError("Geçersiz sayfa numarası.");
        muCall([&] { p = pdf_load_page(C(), d.pdf(), n); });
    }
    ~Sayfa() { if (p) fz_drop_page(C(), &p->super); }
    Sayfa(const Sayfa &) = delete;
    Sayfa &operator=(const Sayfa &) = delete;
};

// Yapılandırılmış metin (RAII)
struct Metin {
    fz_stext_page *st = nullptr;
    Metin(const Document &d, int n)
    {
        fz_page *p = nullptr;
        try {
            muCall([&] {
                p = fz_load_page(C(), d.fz(), n);
                st = fz_new_stext_page_from_page(C(), p, nullptr);
            });
        } catch (...) {
            fz_drop_page(C(), p);
            throw;
        }
        fz_drop_page(C(), p);
    }
    ~Metin() { fz_drop_stext_page(C(), st); }
    Metin(const Metin &) = delete;
    Metin &operator=(const Metin &) = delete;
};

QString satirMetni(fz_stext_line *l)
{
    QString s;
    for (fz_stext_char *ch = l->first_char; ch; ch = ch->next)
        s += QString::fromUcs4(reinterpret_cast<const char32_t *>(&ch->c), 1);
    return s;
}

// Karakterlerden baskın biçimi çıkarır
void bicimOku(const QList<fz_stext_char *> &karakterler, TextBlock &b)
{
    QHash<int, int> boyutlar;
    fz_stext_char *ornek = nullptr;
    for (fz_stext_char *ch : karakterler) {
        if (ch->c == ' ')
            continue;
        boyutlar[qRound(ch->size * 2)]++;
        if (!ornek)
            ornek = ch;
    }
    int enCok = 0, boyut = 22;
    for (auto it = boyutlar.begin(); it != boyutlar.end(); ++it)
        if (it.value() > enCok) {
            enCok = it.value();
            boyut = it.key();
        }
    b.fontSize = boyut / 2.0;
    if (!ornek)
        return;
    b.baseline = ornek->origin.y;
    b.color = QColor((ornek->argb >> 16) & 0xff, (ornek->argb >> 8) & 0xff, ornek->argb & 0xff);
    if (ornek->font) {
        b.fontName = QString::fromUtf8(fz_font_name(C(), ornek->font));
        b.bold = fz_font_is_bold(C(), ornek->font) || (ornek->flags & FZ_STEXT_BOLD);
        b.italic = fz_font_is_italic(C(), ornek->font);
        const QString ad = b.fontName.toLower();
        // Gömülü yazı tiplerinin bayrakları çoğu zaman güvenilmez; ada göre karar ver
        static const char *serifler[] = {"times", "serif", "georgia", "garamond", "cambria", "roman", "book", "minion",
                                         "palatino", "baskerville", "constantia", "caslon", "liberationserif", "tinos"};
        static const char *sabitler[] = {"courier", "mono", "consol", "menlo", "lucidaconsole", "cousine"};
        b.serif = false;
        for (const char *x : serifler)
            if (ad.contains(QLatin1String(x)) && !ad.contains(QLatin1String("sans")))
                b.serif = true;
        b.mono = fz_font_is_monospaced(C(), ornek->font);
        for (const char *x : sabitler)
            if (ad.contains(QLatin1String(x)))
                b.mono = true;
        if (ad.contains(QLatin1String("bold")) || ad.contains(QLatin1String("black")) || ad.contains(QLatin1String("heavy")) ||
            ad.contains(QLatin1String("semibold")))
            b.bold = true;
        if (ad.contains(QLatin1String("italic")) || ad.contains(QLatin1String("oblique")))
            b.italic = true;
    }
}

TextBlock alanBicimi(const Document &doc, int page, const QRectF &r)
{
    TextBlock b;
    b.page = page;
    b.rect = r;
    Metin m(doc, page);
    QList<fz_stext_char *> kar;
    for (fz_stext_block *bl = m.st->first_block; bl; bl = bl->next) {
        if (bl->type != FZ_STEXT_BLOCK_TEXT)
            continue;
        for (fz_stext_line *l = bl->u.t.first_line; l; l = l->next)
            for (fz_stext_char *ch = l->first_char; ch; ch = ch->next)
                if (r.contains(qr(fz_rect_from_quad(ch->quad)).center()))
                    kar.append(ch);
    }
    bicimOku(kar, b);
    return b;
}

QString aileAdi(const TextBlock &b)
{
    return b.mono ? QStringLiteral("monospace") : b.serif ? QStringLiteral("serif") : QStringLiteral("sans-serif");
}

// Açık sayfada geçici karartma açıklamasıyla bölgeyi uygular
void bolgeUygula(pdf_page *p, const QRectF &r, int metin, int resim, int cizim)
{
    fz_context *c = C();
    pdf_annot *a = nullptr;
    const fz_rect alan = fr(r);
    try {
        muCall([&] {
            a = pdf_create_annot(c, p, PDF_ANNOT_REDACT);
            pdf_set_annot_rect(c, a, alan);
            pdf_redact_options o{};
            o.black_boxes = 0;
            o.text = metin;
            o.image_method = resim;
            o.line_art = cizim;
            pdf_apply_redaction(c, a, &o);
        });
    } catch (...) {
        pdf_drop_annot(c, a);
        throw;
    }
    pdf_drop_annot(c, a);
}

QList<pdf_annot *> karartmalar(pdf_page *p)
{
    QList<pdf_annot *> l;
    muCall([&] {
        for (pdf_annot *a = pdf_first_annot(C(), p); a; a = pdf_next_annot(C(), a))
            if (pdf_annot_type(C(), a) == PDF_ANNOT_REDACT)
                l.append(a);
    });
    return l;
}

QList<int> tumSayfalar(const Document &d, const QList<int> &pages)
{
    if (!pages.isEmpty())
        return pages;
    QList<int> l;
    for (int i = 0; i < d.pageCount(); ++i)
        l.append(i);
    return l;
}

} // namespace

// ================================================================ karartma

int markRedactions(Document &doc, int page, const QList<QRectF> &rects, const QString &overlayText)
{
    if (rects.isEmpty())
        return 0;
    const QByteArray ust = utf8(overlayText);
    doc.edit("Karartma için işaretle", [&] {
        Sayfa s(doc, page);
        for (const QRectF &r : rects) {
            const fz_rect alan = fr(r);
            pdf_annot *a = nullptr;
            muCall([&] {
                a = pdf_create_annot(C(), s.p, PDF_ANNOT_REDACT);
                pdf_set_annot_rect(C(), a, alan);
                if (ust.size())
                    pdf_dict_puts_drop(C(), pdf_annot_obj(C(), a), "OverlayText", pdf_new_text_string(C(), ust.constData()));
                pdf_update_annot(C(), a);
                pdf_drop_annot(C(), a);
            });
        }
    });
    return int(rects.size());
}

QList<QPair<QString, QString>> redactionPatterns()
{
    return {
        {QStringLiteral("TC kimlik numarası"), QStringLiteral(R"(\b[1-9][0-9]{10}\b)")},
        {QStringLiteral("IBAN"), QStringLiteral(R"(\bTR\d{2}(?:\s?\d{4}){5}\s?\d{2}\b)")},
        {QStringLiteral("E-posta adresi"), QStringLiteral(R"([\w.+-]+@[\w-]+(?:\.[\w-]+)+)")},
        {QStringLiteral("Telefon numarası"), QStringLiteral(R"((?:\+90\s?|0)?\(?5\d{2}\)?[\s-]?\d{3}[\s-]?\d{2}[\s-]?\d{2})")},
        {QStringLiteral("Tarih (gg.aa.yyyy)"), QStringLiteral(R"(\b\d{1,2}[./-]\d{1,2}[./-]\d{2,4}\b)")},
        {QStringLiteral("Kredi kartı numarası"), QStringLiteral(R"(\b(?:\d{4}[\s-]?){3}\d{4}\b)")},
    };
}

int markSearch(Document &doc, const QString &pattern, bool regex, const QList<int> &pages)
{
    if (pattern.isEmpty())
        return 0;
    QMap<int, QList<QRectF>> bulunan;
    for (int i : tumSayfalar(doc, pages)) {
        QStringList arananlar;
        if (regex) {
            const QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
            if (!re.isValid())
                throw MuError("Düzenli ifade geçersiz: " + re.errorString().toStdString());
            QSet<QString> gorulen;
            auto it = re.globalMatch(doc.pageText(i));
            while (it.hasNext()) {
                const QString m = it.next().captured(0).trimmed();
                if (!m.isEmpty() && !gorulen.contains(m)) {
                    gorulen.insert(m);
                    arananlar.append(m);
                }
            }
        } else {
            arananlar.append(pattern);
        }
        for (const QString &a : arananlar)
            for (const QRectF &r : doc.search(i, a))
                bulunan[i].append(r);
    }
    int adet = 0;
    if (bulunan.isEmpty())
        return 0;
    doc.edit("Bul ve karartma için işaretle", [&] {
        for (auto it = bulunan.begin(); it != bulunan.end(); ++it)
            adet += markRedactions(doc, it.key(), it.value());
    });
    return adet;
}

int pendingRedactions(const Document &doc)
{
    if (!doc.isPdf())
        return 0;
    int n = 0;
    for (int i = 0; i < doc.pageCount(); ++i) {
        Sayfa s(doc, i);
        n += int(karartmalar(s.p).size());
    }
    return n;
}

int applyRedactions(Document &doc, const RedactOptions &o)
{
    int adet = 0;
    doc.edit("Karartmaları uygula", [&] {
        for (int i = 0; i < doc.pageCount(); ++i) {
            Sayfa s(doc, i);
            const int n = int(karartmalar(s.p).size());
            if (!n)
                continue;
            adet += n;
            pdf_redact_options r{};
            r.black_boxes = o.blackBoxes ? 1 : 0;
            r.image_method = o.images ? PDF_REDACT_IMAGE_PIXELS : PDF_REDACT_IMAGE_NONE;
            r.line_art = o.lineArt ? PDF_REDACT_LINE_ART_REMOVE_IF_COVERED : PDF_REDACT_LINE_ART_NONE;
            r.text = PDF_REDACT_TEXT_REMOVE;
            muCall([&] { pdf_redact_page(C(), doc.pdf(), s.p, &r); });
        }
    });
    return adet;
}

int cancelRedactions(Document &doc)
{
    int adet = 0;
    doc.edit("Karartmaları iptal et", [&] {
        for (int i = 0; i < doc.pageCount(); ++i) {
            Sayfa s(doc, i);
            for (pdf_annot *a : karartmalar(s.p)) {
                muCall([&] { pdf_delete_annot(C(), s.p, a); });
                ++adet;
            }
        }
    });
    return adet;
}

// ================================================================ temizleme

QStringList sanitize(Document &doc, const SanitizeOptions &o)
{
    QStringList yapilan;
    doc.edit("Belgeyi temizle", [&] {
        fz_context *c = C();
        pdf_document *pdf = doc.pdf();
        int bilgi = 0, xmp = 0, betik = 0, ek = 0, kucuk = 0, ozel = 0, katman = 0;
        muCall([&] {
            pdf_obj *trailer = pdf_trailer(c, pdf);
            pdf_obj *kok = pdf_dict_get(c, trailer, PDF_NAME(Root));
            if (o.metadata) {
                pdf_obj *info = pdf_dict_get(c, trailer, PDF_NAME(Info));
                if (info) {
                    bilgi = pdf_dict_len(c, info);
                    pdf_dict_del(c, trailer, PDF_NAME(Info));
                }
                if (pdf_dict_get(c, kok, PDF_NAME(Metadata))) {
                    pdf_dict_del(c, kok, PDF_NAME(Metadata));
                    xmp = 1;
                }
            }
            pdf_obj *adlar = pdf_dict_get(c, kok, PDF_NAME(Names));
            if (o.javascript) {
                if (pdf_dict_get(c, adlar, PDF_NAME(JavaScript))) {
                    pdf_dict_del(c, adlar, PDF_NAME(JavaScript));
                    ++betik;
                }
                if (pdf_dict_gets(c, kok, "OpenAction")) {
                    pdf_dict_dels(c, kok, "OpenAction");
                    ++betik;
                }
                if (pdf_dict_get(c, kok, PDF_NAME(AA))) {
                    pdf_dict_del(c, kok, PDF_NAME(AA));
                    ++betik;
                }
                pdf_obj *form = pdf_dict_get(c, kok, PDF_NAME(AcroForm));
                if (pdf_dict_get(c, form, PDF_NAME(XFA))) {
                    pdf_dict_del(c, form, PDF_NAME(XFA));
                    ++betik;
                }
            }
            if (o.embeddedFiles && pdf_dict_get(c, adlar, PDF_NAME(EmbeddedFiles))) {
                pdf_dict_del(c, adlar, PDF_NAME(EmbeddedFiles));
                ++ek;
            }
            if (o.embeddedFiles && pdf_dict_get(c, kok, PDF_NAME(AF))) {
                pdf_dict_del(c, kok, PDF_NAME(AF));
                ++ek;
            }
            if (o.privateData && pdf_dict_get(c, kok, PDF_NAME(PieceInfo))) {
                pdf_dict_del(c, kok, PDF_NAME(PieceInfo));
                ++ozel;
            }
            if (o.hiddenLayers && pdf_dict_get(c, kok, PDF_NAME(OCProperties))) {
                pdf_dict_del(c, kok, PDF_NAME(OCProperties));
                ++katman;
            }
            const int n = pdf_count_pages(c, pdf);
            for (int i = 0; i < n; ++i) {
                pdf_obj *sayfa = pdf_lookup_page_obj(c, pdf, i);
                if (o.thumbnails && pdf_dict_get(c, sayfa, PDF_NAME(Thumb))) {
                    pdf_dict_del(c, sayfa, PDF_NAME(Thumb));
                    ++kucuk;
                }
                if (o.privateData && pdf_dict_get(c, sayfa, PDF_NAME(PieceInfo))) {
                    pdf_dict_del(c, sayfa, PDF_NAME(PieceInfo));
                    ++ozel;
                }
                if (o.javascript && pdf_dict_get(c, sayfa, PDF_NAME(AA))) {
                    pdf_dict_del(c, sayfa, PDF_NAME(AA));
                    ++betik;
                }
                pdf_obj *liste = pdf_dict_get(c, sayfa, PDF_NAME(Annots));
                for (int k = pdf_array_len(c, liste) - 1; k >= 0; --k) {
                    pdf_obj *a = pdf_array_get(c, liste, k);
                    pdf_obj *tur = pdf_dict_get(c, a, PDF_NAME(Subtype));
                    const bool baglanti = pdf_name_eq(c, tur, PDF_NAME(Link));
                    const bool alan = pdf_name_eq(c, tur, PDF_NAME(Widget));
                    const bool dosya = pdf_name_eq(c, tur, PDF_NAME(FileAttachment));
                    const bool popup = pdf_name_eq(c, tur, PDF_NAME(Popup));
                    bool sil = false;
                    if (o.links && baglanti) sil = true;
                    if (o.embeddedFiles && dosya) { sil = true; ++ek; }
                    if (o.comments && !baglanti && !alan) sil = true;
                    if (o.comments && popup) sil = true;
                    if (sil) {
                        pdf_array_delete(c, liste, k);
                        continue;
                    }
                    if (o.javascript) {
                        pdf_obj *eylem = pdf_dict_get(c, a, PDF_NAME(A));
                        if (pdf_name_eq(c, pdf_dict_get(c, eylem, PDF_NAME(S)), PDF_NAME(JavaScript))) {
                            pdf_dict_del(c, a, PDF_NAME(A));
                            ++betik;
                        }
                        if (pdf_dict_get(c, a, PDF_NAME(AA))) {
                            pdf_dict_del(c, a, PDF_NAME(AA));
                            ++betik;
                        }
                    }
                }
            }
        });
        if (o.forms)
            muCall([&] { pdf_bake_document(c, pdf, 0, 1); });
        if (bilgi || xmp) yapilan << QStringLiteral("Meta veriler silindi");
        if (betik) yapilan << QStringLiteral("%1 betik / otomatik eylem kaldırıldı").arg(betik);
        if (ek) yapilan << QStringLiteral("Gömülü dosyalar kaldırıldı");
        if (kucuk) yapilan << QStringLiteral("%1 küçük resim silindi").arg(kucuk);
        if (ozel) yapilan << QStringLiteral("Uygulamaya özel veriler silindi");
        if (katman) yapilan << QStringLiteral("Katman tanımları kaldırıldı");
        if (o.comments) yapilan << QStringLiteral("Yorumlar silindi");
        if (o.links) yapilan << QStringLiteral("Bağlantılar silindi");
        if (o.forms) yapilan << QStringLiteral("Form alanları düzleştirildi");
    });
    doc.bump();
    return yapilan;
}

// ================================================================ metin düzenleme

TextBlock textBlockAt(const Document &doc, int page, QPointF pos, bool paragraph)
{
    TextBlock b;
    Metin m(doc, page);
    for (fz_stext_block *bl = m.st->first_block; bl; bl = bl->next) {
        if (bl->type != FZ_STEXT_BLOCK_TEXT)
            continue;
        for (fz_stext_line *l = bl->u.t.first_line; l; l = l->next) {
            if (!qr(l->bbox).adjusted(-2, -2, 2, 2).contains(pos))
                continue;
            QList<fz_stext_char *> kar;
            QStringList satirlar;
            QRectF kutu;
            auto ekle = [&](fz_stext_line *x) {
                satirlar.append(satirMetni(x));
                kutu = kutu.isNull() ? qr(x->bbox) : kutu.united(qr(x->bbox));
                for (fz_stext_char *ch = x->first_char; ch; ch = ch->next)
                    kar.append(ch);
            };
            if (paragraph) {
                for (fz_stext_line *x = bl->u.t.first_line; x; x = x->next)
                    ekle(x);
                b.singleLine = bl->u.t.first_line == bl->u.t.last_line;
            } else {
                ekle(l);
            }
            b.page = page;
            b.rect = kutu;
            // paragrafta satırları boşlukla birleştir (yeniden kırılsın); tirelemeyi kaldır
            QString metin;
            for (int i = 0; i < satirlar.size(); ++i) {
                QString s = satirlar[i].trimmed();
                if (i + 1 < satirlar.size() && s.endsWith(QLatin1Char('-')))
                    s.chop(1);
                else if (i + 1 < satirlar.size())
                    s += QLatin1Char(' ');
                metin += s;
            }
            b.text = metin;
            bicimOku(kar, b);
            return b;
        }
    }
    return b;
}

void removeText(Document &doc, int page, const QRectF &rect)
{
    doc.edit("Metni kaldır", [&] {
        Sayfa s(doc, page);
        bolgeUygula(s.p, rect, PDF_REDACT_TEXT_REMOVE, PDF_REDACT_IMAGE_NONE, PDF_REDACT_LINE_ART_NONE);
    });
}

namespace {
// Taban çizgisi hizalı metin kutusu. HTML motorunda (satır yüksekliği 1.15) ilk taban çizgisi
// kutunun üstünden 0.875 × yazı boyutu aşağıdadır.
QRectF tabanKutusu(const Document &doc, int page, double sol, double taban, double boyut, double genislik, bool tekSatir)
{
    const double ust = taban > 0 ? taban - 0.875 * boyut : 0;
    const double w = tekSatir ? qMax(genislik, doc.pageSize(page).width() - sol - 4) : genislik * 1.03 + 2;
    return QRectF(sol, ust, w, boyut * 1.2);
}
} // namespace

void replaceTextBlock(Document &doc, const TextBlock &old, const TextBlock &updated)
{
    if (!old.valid())
        throw MuError("Düzenlenecek metin bulunamadı.");
    doc.edit("Metni düzenle", [&] {
        removeText(doc, old.page, old.rect.adjusted(-0.5, -0.5, 0.5, 0.5));
        if (!updated.text.trimmed().isEmpty()) {
            const bool tek = old.singleLine && !updated.text.contains(QLatin1Char('\n'));
            QRectF kutu = tabanKutusu(doc, old.page, old.rect.left(), old.baseline > 0 ? old.baseline : old.rect.bottom() - old.fontSize * 0.25,
                                      updated.fontSize, old.rect.width(), tek);
            marks::insertText(doc, old.page, kutu, updated.text, updated.fontSize, updated.color, aileAdi(updated), updated.bold,
                              updated.italic);
        }
    });
}

void deleteContent(Document &doc, int page, const QRectF &rect, bool text, bool images, bool graphics)
{
    doc.edit("Alandaki içeriği sil", [&] {
        Sayfa s(doc, page);
        bolgeUygula(s.p, rect, text ? PDF_REDACT_TEXT_REMOVE : PDF_REDACT_TEXT_NONE,
                    images ? PDF_REDACT_IMAGE_REMOVE : PDF_REDACT_IMAGE_NONE,
                    graphics ? PDF_REDACT_LINE_ART_REMOVE_IF_TOUCHED : PDF_REDACT_LINE_ART_NONE);
    });
}

int findReplace(Document &doc, const QString &find, const QString &replacement, const QList<int> &pages)
{
    if (find.isEmpty())
        return 0;
    struct Yer { int page; QRectF r; TextBlock b; };
    QList<Yer> yerler;
    for (int i : tumSayfalar(doc, pages))
        for (const QRectF &r : doc.search(i, find))
            yerler.append({i, r, alanBicimi(doc, i, r)});
    if (yerler.isEmpty())
        return 0;
    doc.edit("Bul ve değiştir", [&] {
        for (const Yer &y : yerler) {
            removeText(doc, y.page, y.r);
            if (!replacement.isEmpty()) {
                const QRectF kutu = tabanKutusu(doc, y.page, y.r.left(), y.b.baseline, y.b.fontSize, y.r.width(), true);
                marks::insertText(doc, y.page, kutu, replacement, y.b.fontSize, y.b.color, aileAdi(y.b), y.b.bold, y.b.italic);
            }
        }
    });
    return int(yerler.size());
}

// ================================================================ başlıklar

std::vector<OutlineItem> headingsOutline(const Document &doc, int maxLevels)
{
    struct Aday { int page; double size; QString text; double y; };
    QList<Aday> adaylar;
    QHash<int, int> boyutSayisi;   // yarım punto -> karakter
    for (int i = 0; i < doc.pageCount(); ++i) {
        Metin m(doc, i);
        for (fz_stext_block *bl = m.st->first_block; bl; bl = bl->next) {
            if (bl->type != FZ_STEXT_BLOCK_TEXT)
                continue;
            for (fz_stext_line *l = bl->u.t.first_line; l; l = l->next) {
                QHash<int, int> yerel;
                int adet = 0;
                bool kalin = false;
                for (fz_stext_char *ch = l->first_char; ch; ch = ch->next) {
                    if (ch->c == ' ')
                        continue;
                    yerel[qRound(ch->size * 2)]++;
                    ++adet;
                    if (ch->font && fz_font_is_bold(C(), ch->font))
                        kalin = true;
                }
                if (!adet)
                    continue;
                int baskin = 0, enCok = 0;
                for (auto it = yerel.begin(); it != yerel.end(); ++it) {
                    boyutSayisi[it.key()] += it.value();
                    if (it.value() > enCok) { enCok = it.value(); baskin = it.key(); }
                }
                const QString t = satirMetni(l).simplified();
                if (t.size() >= 2 && t.size() <= 140)
                    adaylar.append({i, baskin / 2.0 + (kalin ? 0.01 : 0), t, l->bbox.y0});
            }
        }
    }
    int govde = 0, enCok = 0;
    for (auto it = boyutSayisi.begin(); it != boyutSayisi.end(); ++it)
        if (it.value() > enCok) { enCok = it.value(); govde = it.key(); }
    const double govdeBoyut = govde / 2.0;
    QList<double> boyutlar;
    for (const Aday &a : adaylar)
        if (a.size >= govdeBoyut * 1.15 && !boyutlar.contains(std::round(a.size * 2) / 2))
            boyutlar.append(std::round(a.size * 2) / 2);
    std::sort(boyutlar.begin(), boyutlar.end(), std::greater<double>());
    while (boyutlar.size() > maxLevels)
        boyutlar.removeLast();
    std::vector<OutlineItem> sonuc;
    const Aday *onceki = nullptr;
    for (const Aday &a : adaylar) {
        const int seviye = int(boyutlar.indexOf(std::round(a.size * 2) / 2)) + 1;
        if (seviye <= 0) {
            onceki = nullptr;
            continue;
        }
        // aynı boyutta alt alta satırlar tek başlıktır
        if (onceki && onceki->page == a.page && std::abs(onceki->size - a.size) < 0.3 && a.y - onceki->y < a.size * 1.8 &&
            !sonuc.empty()) {
            sonuc.back().title += QLatin1Char(' ') + a.text;
        } else {
            sonuc.push_back({seviye, a.text, a.page});
        }
        onceki = &a;
    }
    return sonuc;
}

int insertTableOfContents(Document &doc, const std::vector<OutlineItem> &items, const QString &title)
{
    if (items.empty())
        throw MuError("İçindekiler için yer imi ya da başlık yok.");
    const QSizeF ps = doc.pageSize(0);
    const double W = ps.width(), H = ps.height(), kenar = 56, satir = 18, baslikYer = 60;
    const int ilkSayfa = int((H - 2 * kenar - baslikYer) / satir);
    const int digerSayfa = int((H - 2 * kenar) / satir);
    int tocSayfa = 1;
    if (int(items.size()) > ilkSayfa)
        tocSayfa += int(std::ceil(double(int(items.size()) - ilkSayfa) / digerSayfa));
    struct Bag { int tocPage; QRectF r; int hedef; };
    QList<Bag> baglar;
    fz_context *c = C();
    doc.edit("İçindekiler tablosu", [&] {
        size_t k = 0;
        for (int sp = 0; sp < tocSayfa; ++sp) {
            pdf_obj *res = nullptr, *sayfa = nullptr;
            fz_buffer *icerik = nullptr;
            fz_device *dev = nullptr;
            double y = kenar;
            try {
                muCall([&] { dev = pdf_page_write(c, doc.pdf(), fz_make_rect(0, 0, float(W), float(H)), &res, &icerik); });
                auto ciz = [&](const QString &html, const QString &css, double x, double yy, double w) {
                    const QByteArray h = html.toUtf8(), s = (QStringLiteral("body,p{margin:0;padding:0} ") + css).toUtf8();
                    fz_buffer *b = nullptr;
                    fz_story *st = nullptr;
                    try {
                        muCall([&] {
                            b = fz_new_buffer_from_copied_data(c, reinterpret_cast<const unsigned char *>(h.constData()), size_t(h.size()));
                            st = fz_new_story(c, b, s.constData(), 12, nullptr);
                            fz_rect dolu;
                            fz_place_story(c, st, fz_make_rect(0, 0, float(w), 200), &dolu);
                            fz_draw_story(c, st, dev, fz_translate(float(x), float(yy)));
                        });
                    } catch (...) {
                        fz_drop_story(c, st);
                        fz_drop_buffer(c, b);
                        throw;
                    }
                    fz_drop_story(c, st);
                    fz_drop_buffer(c, b);
                };
                if (sp == 0) {
                    ciz(QStringLiteral("<p>%1</p>").arg(title.toHtmlEscaped()),
                        QStringLiteral("p{font-family:sans-serif;font-size:20pt;font-weight:bold;color:#1a3c6e}"), kenar, y, W - 2 * kenar);
                    y += baslikYer;
                }
                const int sigan = sp == 0 ? ilkSayfa : digerSayfa;
                for (int i = 0; i < sigan && k < items.size(); ++i, ++k) {
                    const OutlineItem &it = items[k];
                    const double girinti = (qBound(1, it.level, 6) - 1) * 16;
                    const bool kalin = it.level == 1;
                    ciz(QStringLiteral("<p>%1</p>").arg(it.title.toHtmlEscaped()),
                        QStringLiteral("p{font-family:sans-serif;font-size:%1pt;%2}").arg(kalin ? 11.5 : 10.5)
                            .arg(kalin ? QStringLiteral("font-weight:bold;") : QString()),
                        kenar + girinti, y, W - 2 * kenar - girinti - 50);
                    if (it.page >= 0) {
                        ciz(QStringLiteral("<p>%1</p>").arg(it.page + tocSayfa + 1),
                            QStringLiteral("p{font-family:sans-serif;font-size:10.5pt;text-align:right}"), W - kenar - 50, y, 50);
                        baglar.append({sp, QRectF(kenar + girinti, y - 2, W - 2 * kenar - girinti, satir), it.page + tocSayfa});
                    }
                    y += satir;
                }
                muCall([&] {
                    fz_close_device(c, dev);
                    sayfa = pdf_add_page(c, doc.pdf(), fz_make_rect(0, 0, float(W), float(H)), 0, res, icerik);
                    pdf_insert_page(c, doc.pdf(), sp, sayfa);
                });
            } catch (...) {
                fz_drop_device(c, dev);
                fz_drop_buffer(c, icerik);
                pdf_drop_obj(c, res);
                pdf_drop_obj(c, sayfa);
                throw;
            }
            fz_drop_device(c, dev);
            fz_drop_buffer(c, icerik);
            pdf_drop_obj(c, res);
            pdf_drop_obj(c, sayfa);
        }
        doc.bump();
        for (const Bag &b : baglar)
            annots::addLink(doc, b.tocPage, b.r, QStringLiteral("#page=%1").arg(b.hedef + 1));
    });
    return tocSayfa;
}

} // namespace pa::edit
