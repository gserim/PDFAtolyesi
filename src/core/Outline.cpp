// Yer imleri (PDF ana hattı) okuma ve yazma.
#include <algorithm>
#include <vector>

#include "core/Document.h"

namespace pa {

namespace {

struct HamOge {
    int level;
    const char *title;
    fz_location loc;
    const char *uri;
};

void topla(fz_outline *o, int duzey, std::vector<HamOge> &liste)
{
    for (; o; o = o->next) {
        liste.push_back({duzey, o->title, o->page, o->uri});
        topla(o->down, duzey + 1, liste);
    }
}

} // namespace

std::vector<OutlineItem> Document::outline() const
{
    std::vector<OutlineItem> sonuc;
    if (!m_doc)
        return sonuc;
    fz_context *c = ctx();
    fz_outline *kok = nullptr;
    muCall(c, [&] { kok = fz_load_outline(c, m_doc); });
    std::vector<HamOge> ham;
    topla(kok, 1, ham);
    for (const HamOge &h : ham) {
        int sayfa = -1;
        try {
            muCall(c, [&] { sayfa = fz_page_number_from_location(c, m_doc, h.loc); });
        } catch (const MuError &) {
            sayfa = -1;
        }
        sonuc.push_back({h.level, QString::fromUtf8(h.title ? h.title : ""), sayfa});
    }
    fz_drop_outline(c, kok);
    return sonuc;
}

void Document::setOutline(const std::vector<OutlineItem> &items)
{
    requirePdf();
    // Düzeyleri düzelt: bir öğe bir öncekinden en fazla bir düzey derin olabilir.
    std::vector<int> duzey(items.size());
    std::vector<QByteArray> baslik(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        int onceki = i ? duzey[i - 1] : 0;
        duzey[i] = std::max(1, std::min(items[i].level, onceki + 1));
        baslik[i] = utf8(items[i].title);
    }
    const int sayfaSayisi = pageCount();

    edit("Yer imlerini değiştir", [&] {
        fz_context *c = ctx();
        pdf_document *p = m_pdf;
        std::vector<pdf_obj *> nesne(items.size(), nullptr);
        std::vector<int> ebeveyn(items.size(), -1);   // -1 = kök
        std::vector<int> torun(items.size(), 0);      // alt öğe sayısı (tümü)
        pdf_obj *kok = nullptr;
        try {
            muCall(c, [&] {
                pdf_obj *katalog = pdf_dict_get(c, pdf_trailer(c, p), PDF_NAME(Root));
                pdf_dict_del(c, katalog, PDF_NAME(Outlines));
                if (items.empty())
                    return;
                kok = pdf_add_new_dict(c, p, 4);
                pdf_dict_put(c, kok, PDF_NAME(Type), PDF_NAME(Outlines));
                int yigin[64];
                for (int i = 0; i < 64; ++i) yigin[i] = -1;
                for (size_t i = 0; i < items.size(); ++i) {
                    int d = std::min(duzey[i], 63);
                    int ust = d > 1 ? yigin[d - 1] : -1;
                    ebeveyn[i] = ust;
                    yigin[d] = int(i);
                    for (int k = d + 1; k < 64; ++k) yigin[k] = -1;

                    pdf_obj *o = pdf_add_new_dict(c, p, 6);
                    nesne[i] = o;
                    pdf_dict_put_text_string(c, o, PDF_NAME(Title), baslik[i].constData());
                    int sayfa = items[i].page;
                    if (sayfa >= 0 && sayfa < sayfaSayisi) {
                        pdf_obj *hedef = pdf_new_array(c, p, 2);
                        pdf_array_push(c, hedef, pdf_lookup_page_obj(c, p, sayfa));
                        pdf_array_push(c, hedef, PDF_NAME(Fit));
                        pdf_dict_put_drop(c, o, PDF_NAME(Dest), hedef);
                    }
                    pdf_obj *ustNesne = ust >= 0 ? nesne[size_t(ust)] : kok;
                    pdf_dict_put(c, o, PDF_NAME(Parent), ustNesne);
                    pdf_obj *son = pdf_dict_get(c, ustNesne, PDF_NAME(Last));
                    if (son) {
                        pdf_dict_put(c, son, PDF_NAME(Next), o);
                        pdf_dict_put(c, o, PDF_NAME(Prev), son);
                    } else {
                        pdf_dict_put(c, ustNesne, PDF_NAME(First), o);
                    }
                    pdf_dict_put(c, ustNesne, PDF_NAME(Last), o);
                    for (int a = ust; a >= 0; a = ebeveyn[size_t(a)])
                        ++torun[size_t(a)];
                }
                for (size_t i = 0; i < items.size(); ++i)
                    if (torun[i])
                        pdf_dict_put_int(c, nesne[i], PDF_NAME(Count), torun[i]);
                pdf_dict_put_int(c, kok, PDF_NAME(Count), int(items.size()));
                pdf_dict_put(c, katalog, PDF_NAME(Outlines), kok);
            });
        } catch (...) {
            for (pdf_obj *o : nesne) pdf_drop_obj(c, o);
            pdf_drop_obj(c, kok);
            throw;
        }
        for (pdf_obj *o : nesne) pdf_drop_obj(c, o);
        pdf_drop_obj(c, kok);
    });
}

} // namespace pa
