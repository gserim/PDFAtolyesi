// Çekirdek (MuPDF sarmalayıcı) testleri. Arayüz gerektirmez.
// Kullanım: core_tests [fixtures-klasörü]
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>

#include "core/Document.h"
#include "core/PageOps.h"

using namespace pa;

static int g_hata = 0;
#define KONTROL(kosul)                                                                          \
    do {                                                                                        \
        if (!(kosul)) {                                                                         \
            std::fprintf(stderr, "BAŞARISIZ %s:%d  %s\n", __FILE__, __LINE__, #kosul);          \
            ++g_hata;                                                                           \
        }                                                                                       \
    } while (0)

int main(int argc, char **argv)
{
    QString fix = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral(FIXTURE_DIR);
    QTemporaryDir tmp;
    try {
        // ---- açma, metin, arama ----
        Document d;
        d.open(fix + "/ornek.pdf");
        KONTROL(!d.needsPassword());
        KONTROL(d.pageCount() == 3);
        KONTROL(d.pageText(0).contains(QStringLiteral("ğüşıöç")));
        KONTROL(d.search(1, QStringLiteral("İstanbul")).size() == 1);
        KONTROL(d.searchAll(QStringLiteral("paragraf")).size() == 3);
        QRectF bas = d.search(0, QStringLiteral("Başlık")).value(0);
        KONTROL(d.textInRect(0, bas.adjusted(-2, -2, 2, 2)).startsWith(QStringLiteral("Başlık")));
        QImage img = d.render(0, 1.0);
        KONTROL(img.width() == 595 || img.width() == 596);

        // ---- yer imleri ----
        auto ol = d.outline();
        KONTROL(ol.size() == 3 && ol[1].level == 2 && ol[1].page == 1);
        d.setOutline({{1, QStringLiteral("Bölüm ğ"), 0}, {2, QStringLiteral("Alt"), 2}, {3, QStringLiteral("Derin"), 1}});
        ol = d.outline();
        KONTROL(ol.size() == 3 && ol[0].title == QStringLiteral("Bölüm ğ") && ol[2].level == 3);

        // ---- sayfa işlemleri ve geri al ----
        pages::rotate(d, {0, 2}, 90);
        KONTROL(d.pageRotation(0) == 90 && d.pageRotation(1) == 0);
        KONTROL(d.pageSize(0).width() > d.pageSize(0).height());
        KONTROL(d.undoName() == QStringLiteral("Sayfa döndür"));
        d.undo();
        KONTROL(d.pageRotation(0) == 0);
        d.redo();
        KONTROL(d.pageRotation(0) == 90);
        d.undo();

        pages::insertBlank(d, 1, QSizeF(300, 300));
        KONTROL(d.pageCount() == 4 && qRound(d.pageSize(1).width()) == 300);
        pages::move(d, {1}, 4);
        KONTROL(qRound(d.pageSize(3).width()) == 300);
        pages::remove(d, {3});
        KONTROL(d.pageCount() == 3);
        pages::duplicate(d, {0});
        KONTROL(d.pageCount() == 4 && d.pageText(1).contains(QStringLiteral("Başlık 1")));
        pages::reverse(d);
        KONTROL(d.pageText(0).contains(QStringLiteral("Başlık 3")));
        int eklenen = pages::insertFromFile(d, fix + "/ornek.pdf", -1);
        KONTROL(eklenen == 3 && d.pageCount() == 7);
        for (int i = 0; i < 6; ++i)
            d.undo();
        KONTROL(d.pageCount() == 3 && d.pageText(0).contains(QStringLiteral("Başlık 1")));

        bool hata = false;
        try { pages::remove(d, {0, 1, 2}); } catch (const MuError &) { hata = true; }
        KONTROL(hata);
        KONTROL(pages::parseRanges(QStringLiteral("1-2, 3"), 3) == (QList<int>{0, 1, 2}));
        KONTROL(pages::parseRanges(QStringLiteral("çift"), 5) == (QList<int>{1, 3}));

        // ---- meta veri, kayıt, şifreleme ----
        d.edit("Meta", [&] { d.setMetadata(FZ_META_INFO_TITLE, QStringLiteral("Başlık ğş")); });
        QString yol = tmp.filePath("kayit.pdf");
        d.save(yol);
        KONTROL(!d.modified());
        Document d2;
        d2.open(yol);
        KONTROL(d2.metadata(FZ_META_INFO_TITLE) == QStringLiteral("Başlık ğş"));

        SaveOptions so;
        so.encrypt = SaveOptions::Encrypt::Aes256;
        so.userPassword = QStringLiteral("gizli");
        d.save(tmp.filePath("sifreli.pdf"), so);
        Document d3;
        d3.open(tmp.filePath("sifreli.pdf"));
        KONTROL(d3.needsPassword());
        KONTROL(!d3.authenticate(QStringLiteral("yanlis")));
        KONTROL(d3.authenticate(QStringLiteral("gizli")) && d3.pageCount() == 3);

        Document d4;
        d4.open(fix + "/sifreli.pdf");
        KONTROL(d4.needsPassword() && d4.authenticate(QStringLiteral("1234")));
        pages::rotate(d4, {0}, 90);
        d4.save(tmp.filePath("sifreli2.pdf")); // şifreleme korunur
        Document d5;
        d5.open(tmp.filePath("sifreli2.pdf"));
        KONTROL(d5.needsPassword() && d5.authenticate(QStringLiteral("1234")));
        KONTROL(d5.pageCount() == 3 && d5.pageRotation(0) == 90);

        // değiştirilmemiş belgeyi doğrudan şifreli kaydet + art arda farklı kayıtlar
        Document d7;
        d7.open(fix + "/ornek.pdf");
        d7.save(tmp.filePath("a1.pdf"), so);
        d7.save(tmp.filePath("a2.pdf"));
        d7.save(tmp.filePath("a3.pdf"), so);
        for (const char *ad : {"a1.pdf", "a2.pdf", "a3.pdf"}) {
            Document k;
            k.open(tmp.filePath(QString::fromLatin1(ad)));
            if (k.needsPassword())
                k.authenticate(QStringLiteral("gizli"));
            KONTROL(k.pageCount() == 3);
        }
        // kayıttan sonra geri al hâlâ çalışmalı ve kayıt adımı görünmemeli
        pages::rotate(d7, {1}, 180);
        d7.save(tmp.filePath("a4.pdf"));
        KONTROL(d7.undoName() == QStringLiteral("Sayfa döndür"));
        d7.undo();
        KONTROL(d7.pageRotation(1) == 0 && !d7.canUndo());

        pages::extract(d, {0, 2}, tmp.filePath("parca.pdf"));
        Document d6;
        d6.open(tmp.filePath("parca.pdf"));
        KONTROL(d6.pageCount() == 2 && d6.pageText(1).contains(QStringLiteral("Başlık 3")));

        Document y;
        y.createNew(2);
        KONTROL(y.pageCount() == 2 && y.modified());
        y.save(tmp.filePath("yeni.pdf"));
        KONTROL(QFile::exists(tmp.filePath("yeni.pdf")));
    } catch (const std::exception &e) {
        std::fprintf(stderr, "İSTİSNA: %s\n", e.what());
        return 2;
    }
    if (g_hata == 0)
        std::printf("TÜM ÇEKİRDEK TESTLERİ GEÇTİ\n");
    return g_hata ? 1 : 0;
}
