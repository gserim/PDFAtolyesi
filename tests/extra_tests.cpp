// Aşama A1/A2 çekirdek testleri: yerleşim, görsel karşılaştırma, ekler, katmanlar, betikler,
// form betikleri, toplu işlem.
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>

#include "core/Annotations.h"
#include "core/Batch.h"
#include "core/Barcode.h"
#include "core/Convert.h"
#include "core/Reflow.h"
#include "core/Forms.h"
#include "core/DocExtras.h"
#include "core/Document.h"
#include "core/Editing.h"
#include <algorithm>
#include "core/Layout.h"
#include "core/PageMarks.h"
#include "core/PageObjects.h"
#include "core/PageOps.h"
#include "core/ScanClean.h"
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include "core/Signatures.h"
#include "core/Tagging.h"
#include <QTransform>
#include "core/Spell.h"
#include "core/VisualCompare.h"

using namespace pa;

static int g_hata = 0;
#define KONTROL(kosul)                                                                          \
    do {                                                                                        \
        if (!(kosul)) {                                                                         \
            std::fprintf(stderr, "BAŞARISIZ %s:%d  %s\n", __FILE__, __LINE__, #kosul);          \
            ++g_hata;                                                                           \
        }                                                                                       \
    } while (0)

static QString yaz(const QString &yol, const QByteArray &d)
{
    QFile f(yol);
    f.open(QIODevice::WriteOnly);
    f.write(d);
    return yol;
}

int main(int argc, char **argv)
{
    QString fix = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral(FIXTURE_DIR);
    QTemporaryDir tmp;
    if (qEnvironmentVariableIsSet("TEST_SAKLA"))
        tmp.setAutoRemove(false);
    std::fprintf(stderr, "tmp=%s\n", qPrintable(tmp.path()));
    try {
        Document d;
        d.open(fix + "/ornek.pdf");
        annots::addNote(d, 0, QPointF(300, 300), QStringLiteral("kaynak not"), AnnotStyle());

        // ---- N-up ----
        layout::NUpOptions nu;
        nu.border = true;
        const QString nupYol = tmp.filePath(QStringLiteral("nup.pdf"));
        layout::nup(d, {}, nu, nupYol);
        Document n;
        n.open(nupYol);
        KONTROL(n.pageCount() == 2);
        KONTROL(n.pageSize(0).width() > n.pageSize(0).height());
        const QString t0 = n.pageText(0), t1 = n.pageText(1);
        KONTROL(t0.contains(QStringLiteral("Başlık 1")) && t0.contains(QStringLiteral("Başlık 2")));
        KONTROL(t1.contains(QStringLiteral("Başlık 3")) && !t1.contains(QStringLiteral("Başlık 1")));
        // sol ve sağ yarıda içerik var; sayfa metni sol yarıda "Başlık 1"
        const QRectF b1 = n.search(0, QStringLiteral("Başlık 1")).value(0);
        const QRectF b2 = n.search(0, QStringLiteral("Başlık 2")).value(0);
        KONTROL(!b1.isEmpty() && !b2.isEmpty() && b1.center().x() < n.pageSize(0).width() / 2 && b2.center().x() > n.pageSize(0).width() / 2);
        KONTROL(b1.top() < n.pageSize(0).height() / 2);      // üstte kalmalı (ters çevrilmedi)
        // yorum (not) sayfaya işlendi: render'da yorum simgesi kaynak sayfada yok ama çıktıda piksel var
        QImage r = n.render(0, 1.0);
        KONTROL(!r.isNull());

        // 2x2 ve seçili sayfalar, boş yer
        nu.cols = 2; nu.rows = 2; nu.sheet = QSizeF(595.28, 841.89);
        layout::nup(d, {2, -1, 0}, nu, tmp.filePath(QStringLiteral("nup4.pdf")));
        Document n4;
        n4.open(tmp.filePath(QStringLiteral("nup4.pdf")));
        KONTROL(n4.pageCount() == 1 && n4.pageText(0).contains(QStringLiteral("Başlık 3")) && n4.pageText(0).contains(QStringLiteral("Başlık 1")));

        // ---- kitapçık ----
        KONTROL((layout::bookletOrder(8) == QList<int>{7, 0, 1, 6, 5, 2, 3, 4}));
        KONTROL((layout::bookletOrder(3) == QList<int>{-1, 0, 1, 2}));
        layout::BookletOptions bo;
        layout::booklet(d, {}, bo, tmp.filePath(QStringLiteral("kitapcik.pdf")));
        Document kt;
        kt.open(tmp.filePath(QStringLiteral("kitapcik.pdf")));
        KONTROL(kt.pageCount() == 2);
        KONTROL(kt.pageText(0).contains(QStringLiteral("Başlık 1")) && kt.pageText(1).contains(QStringLiteral("Başlık 2")) &&
                kt.pageText(1).contains(QStringLiteral("Başlık 3")));

        // ---- poster ----
        layout::PosterOptions po;
        layout::poster(d, 0, po, tmp.filePath(QStringLiteral("poster.pdf")));
        Document ps;
        ps.open(tmp.filePath(QStringLiteral("poster.pdf")));
        KONTROL(ps.pageCount() == 4);

        // ---- görsel karşılaştırma ----
        Document yeni;
        yeni.open(fix + "/ornek.pdf");
        edit::findReplace(yeni, QStringLiteral("İstanbul"), QStringLiteral("Ankara"), {1});
        Document eski;
        eski.open(fix + "/ornek.pdf");
        auto sonuc = vcompare::compareToPdf(eski, yeni, vcompare::Mode::Overlay, 80, tmp.filePath(QStringLiteral("fark.pdf")));
        KONTROL(sonuc.size() == 3 && sonuc[0].changedPercent < 0.01 && sonuc[1].changedPercent > 0.5);
        Document fk;
        fk.open(tmp.filePath(QStringLiteral("fark.pdf")));
        KONTROL(fk.pageCount() == 3);
        QImage fi = fk.render(1, 1.0);
        bool kirmizi = false, yesil = false;
        for (int y = 0; y < fi.height() && !(kirmizi && yesil); ++y)
            for (int x = 0; x < fi.width(); ++x) {
                QColor c = fi.pixelColor(x, y);
                if (c.red() > 180 && c.green() < 90) kirmizi = true;
                if (c.green() > 130 && c.red() < 80) yesil = true;
            }
        KONTROL(kirmizi && yesil);
        auto yan = vcompare::compareToPdf(eski, yeni, vcompare::Mode::SideBySide, 60, tmp.filePath(QStringLiteral("yan.pdf")));
        Document yd;
        yd.open(tmp.filePath(QStringLiteral("yan.pdf")));
        KONTROL(yd.pageSize(0).width() > 2.5 * eski.pageSize(0).width());
        // sayfa sayıları farklı
        Document kisa;
        kisa.open(fix + "/ornek.pdf");
        pages::remove(kisa, {2});
        auto fs = vcompare::compareToPdf(eski, kisa, vcompare::Mode::DiffOnly, 50, tmp.filePath(QStringLiteral("fs.pdf")));
        KONTROL(fs.size() == 3 && fs[2].onlyOld);

        // ---- ekler ----
        const QString ekYol = yaz(tmp.filePath(QStringLiteral("not.txt")), "Merhaba ek ğüşiöç");
        attach::add(d, ekYol, QStringLiteral("açıklama"));
        auto ekler = attach::list(d);
        KONTROL(ekler.size() == 1 && ekler[0].name == QStringLiteral("not.txt") && ekler[0].size == QFileInfo(ekYol).size());
        KONTROL(ekler[0].description == QStringLiteral("açıklama"));
        const QString ek2 = yaz(tmp.filePath(QStringLiteral("a.csv")), "1;2\n3;4\n");
        attach::add(d, ek2);
        KONTROL(attach::list(d).size() == 2);
        const QString kayit = tmp.filePath(QStringLiteral("ekli.pdf"));
        d.save(kayit);
        Document ek;
        ek.open(kayit);
        ekler = attach::list(ek);
        KONTROL(ekler.size() == 2);
        for (const auto &a : ekler)
            if (a.name == QStringLiteral("not.txt")) {
                attach::extract(ek, a, tmp.filePath(QStringLiteral("cikan.txt")));
                KONTROL(QFile(tmp.filePath(QStringLiteral("cikan.txt"))).size() == QFileInfo(ekYol).size());
                KONTROL(attach::data(ek, a) == QByteArray("Merhaba ek ğüşiöç"));
            }
        attach::remove(ek, ekler[0]);
        KONTROL(attach::list(ek).size() == 1);
        ek.undo();
        KONTROL(attach::list(ek).size() == 2);

        // ---- katmanlar ----
        const QByteArray pdfKatman =
            "%PDF-1.5\n1 0 obj<</Type/Catalog/Pages 2 0 R/OCProperties<</OCGs[5 0 R 6 0 R]/D<</Order[5 0 R 6 0 R]/ON[5 0 R 6 0 R]>>>>>>endobj\n"
            "2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj\n"
            "3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 200 200]/Contents 4 0 R/Resources<</Properties<</A 5 0 R/B 6 0 R>>>>>>endobj\n"
            "4 0 obj<</Length 120>>stream\n/OC /A BDC 1 0 0 rg 10 10 80 80 re f EMC /OC /B BDC 0 0 1 rg 110 110 80 80 re f EMC\nendstream endobj\n"
            "5 0 obj<</Type/OCG/Name(Kırmızı)>>endobj\n6 0 obj<</Type/OCG/Name(Mavi)>>endobj\n"
            "trailer<</Root 1 0 R/Size 7>>\n%%EOF\n";
        Document kd;
        kd.openFromBuffer(pdfKatman, QStringLiteral("katman.pdf"));
        auto kl = layers::list(kd);
        KONTROL(kl.size() == 2 && kl[0].name == QStringLiteral("Kırmızı") && kl[0].visible && kl[1].visible);
        QImage once = kd.render(0, 1.0);
        KONTROL(once.pixelColor(50, 150).red() > 200 && once.pixelColor(150, 50).blue() > 200);   // (y aşağı): kırmızı altta
        layers::setVisible(kd, kl[0].ui, false);
        QImage sonra = kd.render(0, 1.0);
        KONTROL(sonra.pixelColor(50, 150).red() > 240 && sonra.pixelColor(50, 150).green() > 240);  // beyaz
        KONTROL(sonra.pixelColor(150, 50).blue() > 200);
        KONTROL(!layers::list(kd)[0].visible);
        layers::hideAll(kd);
        KONTROL(!layers::list(kd)[1].visible);
        layers::showAll(kd);
        KONTROL(layers::list(kd)[0].visible && layers::list(kd)[1].visible);
        layers::setVisible(kd, kl[1].ui, false);
        Document kd2;
        kd2.openFromBuffer(kd.toBytes(), QStringLiteral("k2.pdf"));
        for (const auto &l : layers::list(kd2))     // MuPDF kaydederken sırayı değiştirebilir; ada göre bak
            KONTROL(l.visible == (l.name == QStringLiteral("Kırmızı")));

        // ---- belge betikleri ----
        Document js;
        js.open(fix + "/ornek.pdf");
        KONTROL(docjs::list(js).isEmpty());
        docjs::set(js, {docjs::Script::Document, QStringLiteral("baslangic"), QStringLiteral("var x = 1; // ğ")});
        docjs::set(js, {docjs::Script::Document, QStringLiteral("a_ilk"), QStringLiteral("var y = 2;")});
        docjs::set(js, {docjs::Script::OpenAction, QString(), QStringLiteral("app.alert('merhaba');")});
        docjs::set(js, {docjs::Script::BeforePrint, QString(), QStringLiteral("var z = 3;")});
        docjs::set(js, {docjs::Script::Document, QStringLiteral("baslangic"), QStringLiteral("var x = 5;")});
        auto jl = docjs::list(js);
        KONTROL(jl.size() == 4);
        Document js2;
        js2.openFromBuffer(js.toBytes(), QStringLiteral("js.pdf"));
        jl = docjs::list(js2);
        KONTROL(jl.size() == 4 && jl[0].name == QStringLiteral("a_ilk") && jl[1].code == QStringLiteral("var x = 5;"));
        bool acilis = false, yazdir = false;
        for (const auto &s : jl) {
            if (s.trigger == docjs::Script::OpenAction && s.code.contains(QStringLiteral("merhaba"))) acilis = true;
            if (s.trigger == docjs::Script::BeforePrint) yazdir = true;
        }
        KONTROL(acilis && yazdir);
        docjs::remove(js2, jl[0]);
        docjs::remove(js2, {docjs::Script::OpenAction, QString(), QString()});
        KONTROL(docjs::list(js2).size() == 2);

        // ---- barkod ----
        {
            const QString dir = tmp.filePath(QStringLiteral("barkod"));
            QDir().mkpath(dir);
            struct B { barcode::Type t; QString metin; QString ad; barcode::QrLevel l; };
            const QList<B> liste = {
                {barcode::Type::QR, QStringLiteral("https://ornek.com/pdf-atolyesi?x=1"), QStringLiteral("qr1"), barcode::QrLevel::Medium},
                {barcode::Type::QR, QStringLiteral("Merhaba dünya ğüşiöç İ"), QStringLiteral("qr2"), barcode::QrLevel::High},
                {barcode::Type::QR, QString(300, QLatin1Char('A')) + QStringLiteral("0123456789"), QStringLiteral("qr3"), barcode::QrLevel::Low},
                {barcode::Type::QR, QString(900, QLatin1Char('k')), QStringLiteral("qr4"), barcode::QrLevel::Quartile},
                {barcode::Type::Code128, QStringLiteral("PDF-Atolyesi 2026"), QStringLiteral("c128a"), barcode::QrLevel::Low},
                {barcode::Type::Code128, QStringLiteral("123456789012"), QStringLiteral("c128b"), barcode::QrLevel::Low},
                {barcode::Type::Code39, QStringLiteral("ABC-123"), QStringLiteral("c39"), barcode::QrLevel::Low},
                {barcode::Type::EAN13, QStringLiteral("590123412345"), QStringLiteral("ean"), barcode::QrLevel::Low},
            };
            for (const B &b : liste) {
                const QImage im = barcode::render(b.t, b.metin, 6, b.l);
                KONTROL(!im.isNull());
                im.save(dir + QLatin1Char('/') + b.ad + QStringLiteral(".png"));
                yaz(dir + QLatin1Char('/') + b.ad + QStringLiteral(".txt"), b.metin.toUtf8());
            }
            QString hata;
            KONTROL(!barcode::valid(barcode::Type::Code128, QStringLiteral("ğ"), &hata) && !hata.isEmpty());
            KONTROL(!barcode::valid(barcode::Type::EAN13, QStringLiteral("5901234123450"), &hata));   // yanlış kontrol hanesi
            KONTROL(barcode::valid(barcode::Type::EAN13, QStringLiteral("5901234123457"), &hata));
            KONTROL(!barcode::valid(barcode::Type::Code39, QStringLiteral("abc*"), &hata));
            int ver = 0;
            barcode::qrModules(QStringLiteral("a"), barcode::QrLevel::Low, &ver);
            KONTROL(ver == 1);
            barcode::qrModules(QString(100, QLatin1Char('a')), barcode::QrLevel::High, &ver);
            KONTROL(ver > 5);
            if (qEnvironmentVariableIsSet("BARKOD_DIR")) {
                QDir().mkpath(QString::fromLocal8Bit(qgetenv("BARKOD_DIR")));
                for (const B &b : liste)
                    QFile::copy(dir + QLatin1Char('/') + b.ad + QStringLiteral(".png"), QString::fromLocal8Bit(qgetenv("BARKOD_DIR")) + QLatin1Char('/') + b.ad + QStringLiteral(".png")),
                    QFile::copy(dir + QLatin1Char('/') + b.ad + QStringLiteral(".txt"), QString::fromLocal8Bit(qgetenv("BARKOD_DIR")) + QLatin1Char('/') + b.ad + QStringLiteral(".txt"));
            }
        }

        // ---- form betikleri ----
        {
            Document f;
            f.open(fix + "/ornek.pdf");
            const int a = forms::create(f, 0, QRectF(50, 700, 100, 20), forms::FieldType::Text, QStringLiteral("A"));
            const int b = forms::create(f, 0, QRectF(200, 700, 100, 20), forms::FieldType::Text, QStringLiteral("B"));
            const int c = forms::create(f, 0, QRectF(50, 650, 100, 20), forms::FieldType::Text, QStringLiteral("C"));
            forms::FieldScript sc;
            sc.calc = forms::FieldScript::Calc::Sum;
            sc.calcFields = {QStringLiteral("A"), QStringLiteral("B")};
            sc.format = forms::FieldScript::Format::Number;
            sc.decimals = 2;
            sc.separator = 1;
            forms::setScript(f, 0, c, sc);
            forms::setValue(f, 0, a, QStringLiteral("10"));
            forms::setValue(f, 0, b, QStringLiteral("5.5"));
            forms::recalculate(f);
            forms::FieldInfo ci;
            KONTROL(forms::find(f, 0, c, ci));
            KONTROL(ci.value.toDouble() == 15.5);
            KONTROL(forms::formattedValue(f, 0, c) == QStringLiteral("15.50"));
            const forms::FieldScript oku = forms::script(f, 0, c);
            KONTROL(oku.calc == forms::FieldScript::Calc::Sum);
            KONTROL(oku.format == forms::FieldScript::Format::Number);
            KONTROL(oku.calcFields.contains(QStringLiteral("A")) && oku.calcFields.contains(QStringLiteral("B")));
            // doğrulama
            forms::FieldScript dv;
            dv.lowerLimit = dv.upperLimit = true;
            dv.lower = 0;
            dv.upper = 100;
            forms::setScript(f, 0, a, dv);
            KONTROL(forms::validateValue(f, 0, a, QStringLiteral("50")));
            KONTROL(!forms::validateValue(f, 0, a, QStringLiteral("150")));
            KONTROL(!forms::validateValue(f, 0, a, QStringLiteral("-1")));
            // sekme sırası
            forms::setTabOrder(f, 0, {c, b, a});
            const QList<int> so = forms::tabOrder(f, 0);
            KONTROL(so.size() == 3 && so[0] == c && so[1] == b && so[2] == a);
            forms::autoTabOrder(f, 0, forms::TabMode::Row);
            const QList<int> sr = forms::tabOrder(f, 0);
            KONTROL(sr.size() == 3 && sr[0] == c && sr[1] == a && sr[2] == b);   // sayfa uzayı: küçük y = üstte (C önce), sonra A, B soldan sağa
            // kaydet / yükle
            const QString fy = tmp.filePath(QStringLiteral("form.pdf"));
            f.save(fy);
            Document g;
            g.open(fy);
            const auto lst = forms::listAll(g);
            KONTROL(lst.size() == 3);
            for (const auto &fi : lst)
                if (fi.name == QStringLiteral("C"))
                    KONTROL(forms::script(g, fi.page, fi.id).calc == forms::FieldScript::Calc::Sum);
        }

        // ---- toplu işlem ----
        {
            QDir().mkpath(tmp.filePath(QStringLiteral("toplu")));
            const QString g1 = tmp.filePath(QStringLiteral("toplu/bir.pdf"));
            const QString g2 = tmp.filePath(QStringLiteral("toplu/iki.pdf"));
            QFile::copy(fix + "/ornek.pdf", g1);
            QFile::copy(fix + "/ornek.pdf", g2);
            const QString bozuk = yaz(tmp.filePath(QStringLiteral("toplu/bozuk.pdf")), "bu pdf degil");
            batch::Job job;
            job.files = {g1, bozuk, g2};
            job.outDir = tmp.filePath(QStringLiteral("toplu/cikti"));
            batch::Step w;
            w.kind = QStringLiteral("filigran");
            w.params = {{QStringLiteral("metin"), QStringLiteral("GIZLI")}};
            batch::Step no;
            no.kind = QStringLiteral("sayfa_no");
            batch::Step mt;
            mt.kind = QStringLiteral("meta");
            mt.params = {{QStringLiteral("baslik"), QStringLiteral("Toplu Baslik")}};
            batch::Step ak;
            ak.kind = QStringLiteral("aktar");
            ak.params = {{QStringLiteral("bicim"), QStringLiteral("txt")}};
            job.steps = {w, no, mt, ak};
            // şablon gidiş-dönüş
            const QList<batch::Step> geri = batch::stepsFromJson(batch::stepsToJson(job.steps));
            KONTROL(geri.size() == 4 && geri[0].kind == QStringLiteral("filigran") &&
                    geri[0].params.value(QStringLiteral("metin")).toString() == QStringLiteral("GIZLI"));
            bool yakalandi = false;
            try { batch::stepsFromJson("{bozuk"); } catch (const std::exception &) { yakalandi = true; }
            KONTROL(yakalandi);
            int cagri = 0;
            const auto sonuc = batch::run(job, [&](int, int, const QString &) { ++cagri; return true; });
            KONTROL(cagri >= 3);
            KONTROL(sonuc.size() == 3);
            KONTROL(sonuc[0].ok && sonuc[2].ok && !sonuc[1].ok && !sonuc[1].error.isEmpty());
            KONTROL(QFile::exists(sonuc[0].output) && sonuc[0].output.endsWith(QStringLiteral("bir_islendi.pdf")));
            KONTROL(sonuc[0].extra.size() == 1 && QFile::exists(sonuc[0].extra[0]));
            Document o;
            o.open(sonuc[0].output);
            KONTROL(o.pageText(0).contains(QStringLiteral("GIZLI")));
            KONTROL(o.metadata(FZ_META_INFO_TITLE) == QStringLiteral("Toplu Baslik"));
            // parola + açma
            batch::Job pj;
            pj.files = {g1};
            pj.outDir = job.outDir;
            pj.suffix = QStringLiteral("_p");
            batch::Step pw;
            pw.kind = QStringLiteral("parola");
            pw.params = {{QStringLiteral("kullanici"), QStringLiteral("abc")}};
            pj.steps = {pw};
            const auto pr = batch::run(pj);
            KONTROL(pr.size() == 1 && pr[0].ok);
            Document pd;
            pd.open(pr[0].output);
            KONTROL(pd.needsPassword() && !pd.authenticate(QStringLiteral("yanlis")));
            Document pd2;
            pd2.open(pr[0].output);
            KONTROL(pd2.authenticate(QStringLiteral("abc")));
            batch::Job aj;
            aj.files = {pr[0].output};
            aj.password = QStringLiteral("abc");
            aj.outDir = job.outDir;
            aj.suffix = QStringLiteral("_acik");
            batch::Step pk;
            pk.kind = QStringLiteral("parola_kaldir");
            aj.steps = {pk};
            const auto ar = batch::run(aj);
            KONTROL(ar.size() == 1 && ar[0].ok);
            Document ad;
            ad.open(ar[0].output);
            KONTROL(!ad.needsPassword());
            // sayfa silme: tüm sayfalar silinemez
            batch::Job sj;
            sj.files = {g1};
            sj.outDir = job.outDir;
            sj.suffix = QStringLiteral("_s");
            batch::Step ss;
            ss.kind = QStringLiteral("sayfa_sil");
            ss.params = {{QStringLiteral("sayfalar"), QStringLiteral("1-999")}};
            sj.steps = {ss};
            const auto sr2 = batch::run(sj);
            KONTROL(sr2.size() == 1 && !sr2[0].ok);
            // kaynağın üzerine yazma koruması
            batch::Job uj;
            uj.files = {g2};
            uj.suffix = QString();
            uj.steps = {mt};
            const auto ur = batch::run(uj);
            KONTROL(ur.size() == 1 && !ur[0].ok);
            uj.overwrite = true;
            const auto ur2 = batch::run(uj);
            KONTROL(ur2.size() == 1 && ur2[0].ok);
            Document ud;
            ud.open(g2);
            KONTROL(ud.metadata(FZ_META_INFO_TITLE) == QStringLiteral("Toplu Baslik"));
        }

        // ---- yazım denetimi (kelime listesiyle) ----
        {
            Document sd;
            sd.open(fix + "/ornek.pdf");
            annots::addNote(sd, 0, QPointF(100, 100), QStringLiteral("Bu bir denme yazisi"), AnnotStyle());
            const int fid = forms::create(sd, 0, QRectF(50, 400, 120, 20), forms::FieldType::Text, QStringLiteral("T"));
            forms::setValue(sd, 0, fid, QStringLiteral("merhba dunya"));
            auto ch = spell::createWordList({QStringLiteral("bu"), QStringLiteral("bir"), QStringLiteral("deneme"), QStringLiteral("yazısı"),
                                             QStringLiteral("yazisi"), QStringLiteral("merhaba"), QStringLiteral("dünya"), QStringLiteral("dunya")});
            const auto sorunlar = spell::scanDocument(sd, *ch);
            QStringList kelimeler;
            for (const auto &i : sorunlar)
                kelimeler << i.word();
            KONTROL(kelimeler.contains(QStringLiteral("denme")) && kelimeler.contains(QStringLiteral("merhba")));
            KONTROL(!kelimeler.contains(QStringLiteral("bir")));
            KONTROL(ch->suggest(QStringLiteral("denme")).contains(QStringLiteral("deneme")));
            KONTROL(ch->suggest(QStringLiteral("merhba")).contains(QStringLiteral("merhaba")));
            for (const auto &i : sorunlar)
                spell::replaceWord(sd, i, i.word() == QStringLiteral("denme") ? QStringLiteral("deneme") : QStringLiteral("merhaba"));
            KONTROL(spell::scanDocument(sd, *ch).isEmpty());
            ch->ignore(QStringLiteral("xyzzy"));
            KONTROL(ch->check(QStringLiteral("xyzzy")).isEmpty());
        }

        // ---- tarama iyileştirme ----
        {
            // sentetik sayfa: metin satırlarını andıran yatay çubuklar, degrade zemin, lekeler
            auto sayfaYap = [](double egim) {
                QImage im(1240, 1754, QImage::Format_Grayscale8);
                im.fill(255);
                QPainter p(&im);
                p.setPen(Qt::NoPen);
                p.setBrush(Qt::black);
                for (int satir = 0; satir < 30; ++satir)
                    for (int kelime = 0; kelime < 9; ++kelime)
                        p.drawRect(150 + kelime * 110, 200 + satir * 45, 90, 14);
                p.end();
                QTransform t;
                t.translate(620, 877);
                t.rotate(egim);
                t.translate(-620, -877);
                QImage d(im.size(), QImage::Format_Grayscale8);
                d.fill(255);
                QPainter q(&d);
                q.setRenderHint(QPainter::SmoothPixmapTransform);
                q.setTransform(t);
                q.drawImage(0, 0, im);
                return d;
            };
            const QImage egik = sayfaYap(3.0);
            double guven = 0;
            const double ac = scan::detectSkew(egik, 10, &guven);
            KONTROL(std::abs(std::abs(ac) - 3.0) < 0.3);
            // düzeltme sonrası eğrilik ~0
            scan::EnhanceOptions eo;
            eo.mode = scan::EnhanceOptions::Mode::Gray;
            eo.flattenBackground = false;
            double uygulanan = 0;
            const QImage duz = scan::enhanceImage(egik, eo, 150, &uygulanan);
            KONTROL(std::abs(uygulanan - ac) < 0.01);
            std::fprintf(stderr, "eğrilik: bulunan=%.2f güven=%.2f sonra=%.2f\n", ac, guven, scan::detectSkew(duz, 10));
            KONTROL(std::abs(scan::detectSkew(duz, 10)) < 0.3);
            // eğri olmayan sayfa değişmez
            KONTROL(std::abs(scan::detectSkew(sayfaYap(0.0), 10)) < 0.3);
            // boş sayfa: düzeltme yok
            QImage bos(800, 1000, QImage::Format_Grayscale8);
            bos.fill(255);
            KONTROL(scan::detectSkew(bos) == 0);
            // leke temizleme + siyah beyaz
            QImage kirli = sayfaYap(0.0);
            QPainter pk(&kirli);
            pk.setPen(Qt::NoPen);
            pk.setBrush(Qt::black);
            for (int i = 0; i < 200; ++i)
                pk.drawRect(30 + (i * 53) % 1100, 20 + (i * 97) % 120, 2, 2);   // üst boşlukta küçük lekeler
            pk.end();
            scan::EnhanceOptions bw;
            bw.deskew = false;
            bw.flattenBackground = false;
            const QImage temiz = scan::enhanceImage(kirli, bw, 150);
            KONTROL(temiz.format() == QImage::Format_Mono);
            int koyuUst = 0;
            const QImage tg = temiz.convertToFormat(QImage::Format_Grayscale8);
            for (int y = 0; y < 150; ++y)
                for (int x = 0; x < tg.width(); ++x)
                    if (tg.constScanLine(y)[x] < 128) ++koyuUst;
            KONTROL(koyuUst == 0);
            int koyuMetin = 0;
            for (int y = 195; y < 230; ++y)
                for (int x = 0; x < tg.width(); ++x)
                    if (tg.constScanLine(y)[x] < 128) ++koyuMetin;
            KONTROL(koyuMetin > 5000);   // metin korunur
            // arka plan düzeltme: soldan sağa koyulaşan zemin
            QImage golge = sayfaYap(0.0);
            for (int y = 0; y < golge.height(); ++y) {
                uchar *s = golge.scanLine(y);
                for (int x = 0; x < golge.width(); ++x)
                    s[x] = uchar(s[x] * (255 - x * 90 / golge.width()) / 255);
            }
            scan::EnhanceOptions fo;
            fo.deskew = false;
            fo.mode = scan::EnhanceOptions::Mode::Gray;
            fo.despeckle = false;
            const QImage duzGolge = scan::enhanceImage(golge, fo, 150);
            KONTROL(duzGolge.constScanLine(100)[1230] > 235);   // sağ üst boşluk yeniden beyaz
            // tarayıcı kenarı
            QImage kenarli = sayfaYap(0.0);
            QPainter pc(&kenarli);
            pc.fillRect(0, 0, 40, kenarli.height(), Qt::black);
            pc.end();
            scan::EnhanceOptions ko;
            ko.deskew = false;
            ko.flattenBackground = false;
            ko.mode = scan::EnhanceOptions::Mode::Gray;
            const QImage kenarsiz = scan::enhanceImage(kenarli, ko, 150);
            KONTROL(kenarsiz.constScanLine(800)[10] > 240);
            // belge üzerinde
            Document td;
            td.open(fix + "/ornek.pdf");
            scan::EnhanceOptions po;
            po.mode = scan::EnhanceOptions::Mode::Gray;
            scan::enhancePages(td, {0}, 100, po);
            KONTROL(td.pageText(0).isEmpty());   // sayfa resim oldu
            KONTROL(td.pageCount() == 3);
            td.undo();
            KONTROL(td.pageText(0).contains(QStringLiteral("Başlık 1")));
        }

        // ---- B1: sayfa nesneleri ----
        {
            const QByteArray akis =
                "q 1 0 0 rg 100 600 100 50 re f Q\n"
                "q 0 0 1 RG 3 w 300 600 m 400 700 l S Q\n"
                "BT /F1 24 Tf 100 500 Td (Merhaba) Tj ET\n"
                "q 80 0 0 80 100 300 cm /Im1 Do Q\n"
                "0 1 0 rg 50 50 40 40 re f\n";
            QByteArray pdf = "%PDF-1.4\n1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj\n"
                             "2 0 obj<</Type/Pages/Kids[3 0 R]/Count 1>>endobj\n"
                             "3 0 obj<</Type/Page/Parent 2 0 R/MediaBox[0 0 612 792]/Contents 4 0 R/Resources<</Font<</F1 5 0 R>>/XObject<</Im1 6 0 R>>>>>>endobj\n"
                             "4 0 obj<</Length " + QByteArray::number(akis.size()) + ">>stream\n" + akis + "\nendstream endobj\n"
                             "5 0 obj<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>endobj\n"
                             "6 0 obj<</Type/XObject/Subtype/Image/Width 2/Height 2/ColorSpace/DeviceRGB/BitsPerComponent 8/Length 12>>stream\n"
                             "\xff\x00\x00\x00\xff\x00\x00\x00\xff\xff\xff\x00\nendstream endobj\n"
                             "trailer<</Root 1 0 R/Size 7>>\n%%EOF\n";
            Document od;
            od.open(yaz(tmp.filePath(QStringLiteral("nesne.pdf")), pdf));
            auto liste = objects::list(od, 0);
            KONTROL(liste.size() == 5);
            if (liste.size() == 5) {
                KONTROL(liste[0].kind == objects::Kind::Path);
                KONTROL(liste[2].kind == objects::Kind::Text);
                KONTROL(liste[3].kind == objects::Kind::Image);
                KONTROL(liste[0].fill == QColor(255, 0, 0));
                // dikdörtgen: x 100..200, y (üstten) 792-650=142 .. 192
                KONTROL(qAbs(liste[0].bbox.left() - 100) < 1 && qAbs(liste[0].bbox.width() - 100) < 1);
                KONTROL(qAbs(liste[0].bbox.top() - 142) < 1 && qAbs(liste[0].bbox.height() - 50) < 1);
                KONTROL(qAbs(liste[3].bbox.width() - 80) < 1 && qAbs(liste[3].bbox.height() - 80) < 1);
                KONTROL(liste[2].bbox.width() > 60);
                KONTROL(objects::hitTest(od, 0, QPointF(150, 160)) == 0);
                KONTROL(objects::hitTest(od, 0, QPointF(5, 5)) == -1);
                KONTROL(objects::inRect(od, 0, QRectF(90, 130, 130, 80)).contains(0));
                // taşı
                objects::transform(od, 0, {0}, QTransform::fromTranslate(50, 20));
                auto l2 = objects::list(od, 0);
                KONTROL(l2.size() == 5);
                KONTROL(qAbs(l2[0].bbox.left() - 150) < 1 && qAbs(l2[0].bbox.top() - 162) < 1);
                od.undo();
                KONTROL(qAbs(objects::list(od, 0)[0].bbox.left() - 100) < 1);
                // ölçekle (resim, kendi merkezi etrafında 2x)
                {
                    const QRectF r = objects::list(od, 0)[3].bbox;
                    QTransform t;
                    t.translate(r.center().x(), r.center().y());
                    t.scale(2, 2);
                    t.translate(-r.center().x(), -r.center().y());
                    objects::transform(od, 0, {3}, t);
                    const QRectF r2 = objects::list(od, 0)[3].bbox;
                    KONTROL(qAbs(r2.width() - 160) < 1.5 && qAbs(r2.center().x() - r.center().x()) < 1.5);
                    od.undo();
                }
                // sil
                objects::remove(od, 0, {1});
                KONTROL(objects::list(od, 0).size() == 4);
                od.undo();
                // sıra: kırmızı dikdörtgeni en öne al
                objects::reorder(od, 0, {0}, objects::Order::Front);
                auto l3 = objects::list(od, 0);
                KONTROL(l3.size() == 5);
                KONTROL(l3.last().kind == objects::Kind::Path && qAbs(l3.last().bbox.left() - 100) < 1 && l3.last().fill == QColor(255, 0, 0));
                od.undo();
                // en arkaya (yeşil kare)
                objects::reorder(od, 0, {4}, objects::Order::Back);
                auto l4 = objects::list(od, 0);
                KONTROL(l4.first().fill == QColor(0, 255, 0) && qAbs(l4.first().bbox.left() - 50) < 1);
                od.undo();
                // çoğalt
                auto yeni = objects::duplicate(od, 0, {0}, 30, 30);
                auto l5 = objects::list(od, 0);
                KONTROL(l5.size() == 6);
                KONTROL(yeni.size() == 1);
                if (yeni.size() == 1 && yeni[0] < l5.size())
                    KONTROL(qAbs(l5[yeni[0]].bbox.left() - 130) < 1);
                od.undo();
                // renk
                objects::setColors(od, 0, {0}, QColor(0, 0, 255), QColor());
                KONTROL(objects::list(od, 0)[0].fill == QColor(0, 0, 255));
                od.undo();
                // saydamlık
                objects::setOpacity(od, 0, {0}, 0.5);
                KONTROL(objects::list(od, 0).size() == 5);
                const QImage soluk = od.render(0, 1.0);
                od.undo();
                const QImage tam = od.render(0, 1.0);
                KONTROL(soluk.pixelColor(150, 160) != tam.pixelColor(150, 160));
                // resim değiştir ve dışa aktar
                QImage yr(10, 10, QImage::Format_RGB32);
                yr.fill(Qt::blue);
                objects::replaceImage(od, 0, 3, yr);
                const QImage dis = objects::extractImage(od, 0, 3);
                KONTROL(!dis.isNull() && dis.width() == 10);
                KONTROL(od.render(0, 1.0).pixelColor(140, 792 - 340) == QColor(0, 0, 255));
                od.undo();
                // kaydet / yeniden aç
                objects::transform(od, 0, {4}, QTransform::fromTranslate(100, 0));
                const QString kay = tmp.filePath(QStringLiteral("nesne2.pdf"));
                od.save(kay);
                Document od2;
                od2.open(kay);
                KONTROL(qAbs(objects::list(od2, 0)[4].bbox.left() - 150) < 1);
            }
        }

        // ---- B2: yazı tipi koruma ----
        {
            Document fd;
            fd.open(fix + "/ornek.pdf");
            const QString m0 = fd.pageText(0);
            std::fprintf(stderr, "B2 sayfa metni: %s\n", qPrintable(m0.left(80).replace('\n', '|')));
            // ilk satır
            edit::TextBlock tb;
            for (QPointF p : {QPointF(80, 90), QPointF(80, 100), QPointF(80, 110), QPointF(80, 120), QPointF(80, 130), QPointF(80, 150)}) {
                tb = edit::textBlockAt(fd, 0, p, false);
                if (tb.valid()) break;
            }
            KONTROL(tb.valid());
            if (tb.valid()) {
                std::fprintf(stderr, "B2 blok: '%s' font=%s res=%s boyut=%.1f\n", qPrintable(tb.text), qPrintable(tb.fontName), tb.fontRes.constData(), tb.fontSize);
                KONTROL(!tb.fontRes.isEmpty());
                // aynı harflerle yeni metin: özgün yazı tipi korunmalı
                QString yeniMetin = tb.text;
                std::reverse(yeniMetin.begin(), yeniMetin.end());
                if (qEnvironmentVariableIsSet("B2_PNG")) fd.render(0, 2.0).copy(0, 0, 900, 300).save("/tmp/b2_once.png");
                edit::TextBlock y = tb;
                y.text = yeniMetin;
                y.rect = QRectF();
                QString eksik;
                const bool kk = edit::canKeepFont(fd, tb, yeniMetin, &eksik);
                std::fprintf(stderr, "B2 canKeep=%d eksik='%s'\n", kk, qPrintable(eksik));
                KONTROL(kk);
                auto rap = edit::replaceTextBlock(fd, tb, y);
                KONTROL(rap.fontKept);
                if (qEnvironmentVariableIsSet("B2_PNG")) fd.render(0, 2.0).copy(0, 0, 900, 300).save("/tmp/b2_sonra.png");
                KONTROL(fd.pageText(0).contains(yeniMetin));
                // aynı yazı tipi: yeni yazı tipi kaynağı eklenmedi
                edit::TextBlock tb2 = edit::textBlockAt(fd, 0, QPointF(tb.rect.left() + 3, tb.baseline - 3), false);
                KONTROL(tb2.valid() && tb2.fontName == tb.fontName);
                fd.undo();
                KONTROL(fd.pageText(0).contains(tb.text));
                // olmayan harf: standart yazı tipine döner, metin yine de yazılır
                edit::TextBlock z = tb;
                z.text = tb.text + QStringLiteral(" 中文");
                z.rect = QRectF();
                QString eks;
                KONTROL(!edit::canKeepFont(fd, tb, z.text, &eks) && !eks.isEmpty());
                auto rap2 = edit::replaceTextBlock(fd, tb, z);
                KONTROL(!rap2.fontKept && !rap2.note.isEmpty());
                KONTROL(fd.pageText(0).contains(tb.text));
                fd.undo();
                // bul-değiştir
                int korunan = 0;
                const QString ilkSoz = tb.text.section(' ', 0, 0);
                if (ilkSoz.size() >= 3) {
                    QString ters = ilkSoz;
                    std::reverse(ters.begin(), ters.end());
                    const int n = edit::findReplace(fd, ilkSoz, ters, {0}, &korunan);
                    KONTROL(n >= 1 && korunan >= 1);
                    KONTROL(fd.pageText(0).contains(ters));
                    fd.undo();
                }
            }
        }

        // ---- B3: dönüştürme kalitesi ----
        {
            auto zipOku = [&](const QString &yol, const QString &girdi) {
                QByteArray sonuc;
                fz_archive *ar = nullptr;
                fz_buffer *b = nullptr;
                const QByteArray y = yol.toUtf8(), g = girdi.toUtf8();
                try {
                    muCall([&] {
                        ar = fz_open_archive(ctx(), y.constData());
                        if (fz_has_archive_entry(ctx(), ar, g.constData())) {
                            b = fz_read_archive_entry(ctx(), ar, g.constData());
                            unsigned char *v = nullptr;
                            const size_t n = fz_buffer_storage(ctx(), b, &v);
                            sonuc = QByteArray(reinterpret_cast<const char *>(v), qsizetype(n));
                        }
                    });
                } catch (...) {
                }
                fz_drop_buffer(ctx(), b);
                fz_drop_archive(ctx(), ar);
                return sonuc;
            };
            Document md;
            md.open(fix + "/mizanpaj.pdf");
            auto rf = reflow::analyze(md, {});
            KONTROL(rf.pages.size() == 3);
            int basliklar = 0, maddeler = 0, numaralar = 0, tablolar = 0, resimler = 0;
            for (const auto &pg : rf.pages)
                for (const auto &bl : pg.blocks) {
                    if (bl.type == reflow::Block::Paragraph) {
                        if (bl.para.headingLevel) ++basliklar;
                        if (bl.para.list == reflow::ListKind::Bullet) ++maddeler;
                        if (bl.para.list == reflow::ListKind::Number) ++numaralar;
                    } else if (bl.type == reflow::Block::TableBlock) {
                        ++tablolar;
                        KONTROL(bl.table.rows() == 4 && bl.table.cols() == 3);
                        KONTROL(bl.table.grid()[1][2] == QStringLiteral("12,50"));
                    } else ++resimler;
                }
            KONTROL(basliklar >= 4);
            KONTROL(maddeler == 3 && numaralar == 3);
            KONTROL(tablolar == 1 && resimler == 1);
            KONTROL(!rf.header.isEmpty() && !rf.footer.isEmpty());
            // Word
            const QString dx = tmp.filePath(QStringLiteral("mizanpaj_out.docx"));
            convert::exportWord(md, dx);
            const QByteArray belge = zipOku(dx, QStringLiteral("word/document.xml"));
            KONTROL(belge.contains("Heading1") && belge.contains("<w:tbl>") && belge.contains("<w:numPr>") && belge.contains("<w:drawing>"));
            KONTROL(!zipOku(dx, QStringLiteral("word/header1.xml")).isEmpty() && zipOku(dx, QStringLiteral("word/footer1.xml")).contains("PAGE"));
            KONTROL(zipOku(dx, QStringLiteral("word/numbering.xml")).contains("w:abstractNum"));
            // Excel
            const QString xl = tmp.filePath(QStringLiteral("mizanpaj_out.xlsx"));
            convert::exportExcel(md, xl);
            const QByteArray sayfa1 = zipOku(xl, QStringLiteral("xl/worksheets/sheet1.xml"));
            KONTROL(sayfa1.contains("<v>12.5</v>") && sayfa1.contains("Ürün"));
            // PowerPoint
            const QString px = tmp.filePath(QStringLiteral("mizanpaj_out.pptx"));
            convert::exportPowerPoint(md, px);
            const QByteArray slayt1 = zipOku(px, QStringLiteral("ppt/slides/slide1.xml"));
            KONTROL(slayt1.contains("txBox=\"1\"") && slayt1.contains("<a:tbl>") && slayt1.contains("Yıllık Rapor"));
            // eski görünüm modları hâlâ çalışır
            const QString dx2 = tmp.filePath(QStringLiteral("mizanpaj_layout.docx"));
            convert::exportWord(md, dx2, QStringLiteral("docx"), {}, convert::WordMode::Layout);
            KONTROL(!zipOku(dx2, QStringLiteral("word/document.xml")).isEmpty());
            const QString px2 = tmp.filePath(QStringLiteral("mizanpaj_resim.pptx"));
            convert::exportPowerPoint(md, px2, 100, {}, false);
            KONTROL(!zipOku(px2, QStringLiteral("ppt/slides/slide1.xml")).contains("txBox"));
        }

        // ---- B5: erişilebilirlik (etiketli PDF) ----
        {
            const QString kaynak = fix + QStringLiteral("/mizanpaj.pdf");
            const QString etYol = tmp.filePath(QStringLiteral("b5.pdf"));
            auto fark = [](const QImage &a, const QImage &b) {
                if (a.size() != b.size())
                    return 1.0;
                qint64 n = 0;
                for (int y = 0; y < a.height(); ++y)
                    for (int x = 0; x < a.width(); ++x)
                        if (qAbs(qGray(a.pixel(x, y)) - qGray(b.pixel(x, y))) > 24)
                            ++n;
                return double(n) / double(qMax(1, a.width() * a.height()));
            };
            QVector<QImage> once;
            QVector<QString> metinOnce;
            tagging::Report rap;
            {
                Document d;
                d.open(kaynak);
                // fixture LibreOffice'ten etiketli gelir: önce mevcut etiketleri kaldır (yeniden etiketleme yolu)
                const bool ilkEtiketli = tagging::isTagged(d);
                for (int i = 0; i < d.pageCount(); ++i) {
                    once.append(d.render(i, 1.0));
                    metinOnce.append(d.pageText(i));
                }
                if (ilkEtiketli) {
                    tagging::removeTags(d);
                    KONTROL(!tagging::isTagged(d));
                    for (int i = 0; i < d.pageCount(); ++i)
                        KONTROL(fark(once[i], d.render(i, 1.0)) < 0.002);
                }
                annots::addLink(d, 0, QRectF(60, 60, 120, 20), QStringLiteral("https://example.org/"));
                tagging::Options o;
                o.title = QStringLiteral("Mizanpaj Örneği");
                o.placeholderAlt = QStringLiteral("Örnek resim");
                rap = tagging::autoTag(d, o);
                d.save(etYol);
            }
            KONTROL(rap.headings >= 1 && rap.tables == 1 && rap.figures >= 1 && rap.lists >= 1 && rap.links == 1);
            KONTROL(rap.markedSequences > 5 && rap.artifacts >= 1);
            {
                Document d;
                d.open(etYol);
                KONTROL(tagging::isTagged(d));
                const tagging::Summary sm = tagging::summary(d);
                KONTROL(sm.headings == rap.headings && sm.tables == 1 && sm.tablesWithHeader == 1);
                KONTROL(sm.figures == rap.figures && sm.figuresWithAlt == sm.figures);
                KONTROL(sm.links == 1 && sm.lists == rap.lists && sm.mcids > 5 && sm.headingSkips == 0);
                for (int i = 0; i < d.pageCount(); ++i) {
                    KONTROL(fark(once[i], d.render(i, 1.0)) < 0.002);
                    KONTROL(d.pageText(i) == metinOnce[i]);
                }
                const QList<tagging::FigureInfo> fl = tagging::figures(d);
                KONTROL(fl.size() == sm.figures && !fl.isEmpty() && fl[0].alt == QStringLiteral("Örnek resim"));
                if (!fl.isEmpty()) {
                    tagging::setFigureAlt(d, fl[0].objNum, QStringLiteral("Mavi kare logosu"));
                    KONTROL(tagging::figures(d)[0].alt == QStringLiteral("Mavi kare logosu"));
                    tagging::setFigureAlt(d, fl[0].objNum, QString());
                    KONTROL(tagging::summary(d).figuresWithAlt == sm.figures - 1);
                }
                bool yinelemeHata = false;
                try { tagging::autoTag(d, {}); } catch (const std::exception &) { yinelemeHata = true; }
                KONTROL(yinelemeHata);
                tagging::Options yo;
                yo.replace = true;
                tagging::autoTag(d, yo);
                KONTROL(tagging::summary(d).headings == sm.headings && tagging::summary(d).tables == 1);
                d.undo();
                d.undo();
                KONTROL(tagging::isTagged(d));
            }
            // bağımsız doğrulama: yapı ağacı ile içerik akışındaki MCID'ler
            const QString py = yaz(tmp.filePath(QStringLiteral("b5kontrol.py")), QByteArray(R"PY(
import sys, re, pikepdf
pdf = pikepdf.open(sys.argv[1])
root = pdf.Root
assert root.MarkInfo.Marked == True
assert '/StructTreeRoot' in root and '/Lang' in root
pt = root.StructTreeRoot.ParentTree.Nums
tablo = {}
for i in range(0, len(pt), 2):
    tablo[int(pt[i])] = pt[i+1]
toplamMcid = 0
for idx, page in enumerate(pdf.pages):
    veri = b''
    c = page.obj.get('/Contents')
    streams = list(c) if isinstance(c, pikepdf.Array) else [c]
    for s in streams:
        veri += s.read_bytes() + b'\n'
    bdc = len(re.findall(rb'\bBDC\b', veri)) + len(re.findall(rb'\bBMC\b', veri))
    emc = len(re.findall(rb'\bEMC\b', veri))
    assert bdc == emc, (idx, bdc, emc)
    ids = sorted(int(x) for x in re.findall(rb'/MCID\s+(\d+)', veri))
    assert ids == list(range(len(ids))), (idx, ids)
    if ids:
        assert '/StructParents' in page.obj
        dizi = tablo[int(page.obj.StructParents)]
        assert len(dizi) == len(ids), (idx, len(dizi), len(ids))
    toplamMcid += len(ids)
print('OK', toplamMcid)
)PY"));
            QProcess pr;
            pr.start(QStringLiteral("python3"), {QStringLiteral("-I"), py, etYol});
            pr.waitForFinished(60000);
            const QString cikti = QString::fromLocal8Bit(pr.readAllStandardOutput());
            if (!cikti.startsWith(QStringLiteral("OK")))
                std::fprintf(stderr, "B5 python: %s %s\n", qPrintable(cikti), pr.readAllStandardError().constData());
            KONTROL(cikti.startsWith(QStringLiteral("OK")));
            QProcess qp;
            qp.start(QStringLiteral("qpdf"), {QStringLiteral("--check"), etYol});
            qp.waitForFinished(60000);
            KONTROL(qp.exitCode() == 0);
            QProcess pi;
            pi.start(QStringLiteral("pdfinfo"), {etYol});
            pi.waitForFinished(60000);
            KONTROL(QString::fromLocal8Bit(pi.readAllStandardOutput()).contains(QRegularExpression(QStringLiteral("Tagged:\\s+yes"))));
            // etiketleri kaldır: görünüm değişmez, işaretler gider
            {
                Document d;
                d.open(etYol);
                tagging::removeTags(d);
                KONTROL(!tagging::isTagged(d));
                const QByteArray ic = objects::pageContent(d, 0);
                KONTROL(!ic.contains("BDC") && !ic.contains("MCID"));
                for (int i = 0; i < d.pageCount(); ++i)
                    KONTROL(fark(once[i], d.render(i, 1.0)) < 0.002);
            }
        }

        // ---- B4: imzalar (DocMDP, LTV, belge zaman damgası, rapor) ----
        {
            const QString pk = tmp.filePath(QStringLiteral("pki"));
            QDir().mkpath(pk + "/newcerts");
            auto openssl = [&](const QStringList &args, const QByteArray &girdi = {}) -> bool {
                QProcess p;
                p.setWorkingDirectory(pk);
                p.start(QStringLiteral("openssl"), args);
                if (!p.waitForStarted(5000))
                    return false;
                if (!girdi.isEmpty())
                    p.write(girdi);
                p.closeWriteChannel();
                p.waitForFinished(30000);
                if (p.exitCode() != 0)
                    std::fprintf(stderr, "openssl %s -> %s\n", qPrintable(args.join(' ')), p.readAllStandardError().constData());
                return p.exitCode() == 0;
            };
            yaz(pk + "/index.txt", "");
            yaz(pk + "/serial", "1000\n");
            yaz(pk + "/tsaserial", "01\n");
            yaz(pk + "/crlnumber", "01\n");
            const QString cnf = QStringLiteral(
                "[ca]\ndefault_ca=CA_default\n[CA_default]\ndir=%1\ndatabase=%1/index.txt\nnew_certs_dir=%1/newcerts\nserial=%1/serial\ncrlnumber=%1/crlnumber\n"
                "default_md=sha256\ndefault_days=365\npolicy=pol\ncertificate=%1/ca.crt\nprivate_key=%1/ca.key\ndefault_crl_days=7\nunique_subject=no\n"
                "[pol]\ncommonName=supplied\n[req]\ndistinguished_name=dn\nprompt=no\n[dn]\nCN=x\n"
                "[ca_ext]\nbasicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\nsubjectKeyIdentifier=hash\n"
                "[leaf_ext]\nbasicConstraints=CA:FALSE\nkeyUsage=critical,digitalSignature,nonRepudiation\nextendedKeyUsage=emailProtection\n"
                "authorityInfoAccess=OCSP;URI:http://ocsp.test/,caIssuers;URI:http://ca.test/ca.crt\ncrlDistributionPoints=URI:http://crl.test/ca.crl\n"
                "[tsa_ext]\nbasicConstraints=CA:FALSE\nkeyUsage=critical,digitalSignature\nextendedKeyUsage=critical,timeStamping\n"
                "authorityInfoAccess=OCSP;URI:http://ocsp.test/,caIssuers;URI:http://ca.test/ca.crt\ncrlDistributionPoints=URI:http://crl.test/ca.crl\n"
                "[tsa]\ndefault_tsa=tsa1\n[tsa1]\ndir=%1\nserial=%1/tsaserial\ncrypto_device=builtin\nsigner_cert=%1/tsa.crt\ncerts=%1/ca.crt\n"
                "signer_key=%1/tsa.key\nsigner_digest=sha256\ndefault_policy=1.2.3.4.1\ndigests=sha256,sha1\naccuracy=secs:1\ntsa_name=yes\n"
                "ess_cert_id_alg=sha256\n").arg(pk);
            yaz(pk + "/openssl.cnf", cnf.toUtf8());
            bool pkiOk = openssl({"req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "ca.key", "-out", "ca.crt", "-days", "3650", "-subj",
                                  "/CN=Deneme Kok CA/O=Deneme", "-config", "openssl.cnf", "-extensions", "ca_ext"});
            for (const QString &kim : {QStringLiteral("leaf"), QStringLiteral("tsa")}) {
                pkiOk = pkiOk && openssl({"req", "-new", "-newkey", "rsa:2048", "-nodes", "-keyout", kim + ".key", "-out", kim + ".csr", "-subj",
                                          kim == "leaf" ? "/CN=Mehmet Kaya/O=Deneme/emailAddress=mehmet@ornek.com" : "/CN=Deneme Zaman Damgasi",
                                          "-config", "openssl.cnf"});
                pkiOk = pkiOk && openssl({"ca", "-batch", "-config", "openssl.cnf", "-in", kim + ".csr", "-out", kim + ".crt", "-extensions",
                                          kim == "leaf" ? "leaf_ext" : "tsa_ext", "-notext"});
            }
            pkiOk = pkiOk && openssl({"pkcs12", "-export", "-inkey", "leaf.key", "-in", "leaf.crt", "-certfile", "ca.crt", "-out", "leaf.pfx",
                                      "-passout", "pass:parola"});
            pkiOk = pkiOk && openssl({"x509", "-in", "ca.crt", "-outform", "DER", "-out", "ca.der"});
            KONTROL(pkiOk);
            if (pkiOk) {
                bool ocspKapali = false;
                int ag = 0;
                auto dosya = [&](const QString &ad) {
                    QFile f(pk + "/" + ad);
                    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
                };
                const sig::HttpFn http = [&](const QString &url, const QByteArray &govde, const QString &) -> QByteArray {
                    ++ag;
                    if (url.contains("ocsp.test")) {
                        if (ocspKapali)
                            return {};
                        yaz(pk + "/ocsp.req", govde);
                        QFile::remove(pk + "/ocsp.resp");
                        openssl({"ocsp", "-index", "index.txt", "-CA", "ca.crt", "-rsigner", "ca.crt", "-rkey", "ca.key", "-reqin", "ocsp.req",
                                 "-respout", "ocsp.resp", "-ndays", "1"});
                        return dosya("ocsp.resp");
                    }
                    if (url.contains("ca.test"))
                        return dosya("ca.der");
                    if (url.contains("crl.test")) {
                        openssl({"ca", "-config", "openssl.cnf", "-gencrl", "-out", "ca.crl.pem"});
                        openssl({"crl", "-in", "ca.crl.pem", "-outform", "DER", "-out", "ca.crl"});
                        return dosya("ca.crl");
                    }
                    if (url.contains("tsa.test")) {
                        yaz(pk + "/ts.req", govde);
                        QFile::remove(pk + "/ts.resp");
                        openssl({"ts", "-reply", "-queryfile", "ts.req", "-config", "openssl.cnf", "-out", "ts.resp"});
                        return dosya("ts.resp");
                    }
                    return {};
                };
                sig::SignerSource kaynak;
                kaynak.pfxPath = pk + "/leaf.pfx";
                kaynak.password = QStringLiteral("parola");

                // --- DocMDP + neden/yer ---
                const QString kaynakPdf = tmp.filePath(QStringLiteral("b4_kaynak.pdf"));
                QFile::copy(fix + "/ornek.pdf", kaynakPdf);
                Document b0;
                b0.open(kaynakPdf);
                sig::SignOptions so;
                so.reason = QStringLiteral("Onaylıyorum");
                so.location = QStringLiteral("Ankara");
                so.certify = 2;
                so.tsaPost = [&](const QString &url, const QByteArray &istek) { return http(url, istek, QStringLiteral("application/timestamp-query")); };
                so.tsaUrl = QStringLiteral("http://tsa.test/");
                const QString sertifikali = tmp.filePath(QStringLiteral("b4_sertifikali.pdf"));
                sig::signNew(b0, 0, QRectF(300, 650, 220, 80), kaynak, so, sertifikali);
                Document b1;
                b1.open(sertifikali);
                QList<sig::SigStatus> d1 = sig::verifyAll(b1);
                KONTROL(d1.size() == 1 && d1[0].isSigned && d1[0].digestOk);
                if (!d1.isEmpty()) {
                    KONTROL(d1[0].certifyLevel == 2);
                    KONTROL(d1[0].reason == QStringLiteral("Onaylıyorum") && d1[0].location == QStringLiteral("Ankara"));
                    KONTROL(d1[0].signerCert.subject == QStringLiteral("Mehmet Kaya") && d1[0].signerCert.issuer == QStringLiteral("Deneme Kok CA"));
                    KONTROL(d1[0].hashAlgorithm.startsWith(QStringLiteral("SHA-")));
                    KONTROL(d1[0].hasTimestamp && d1[0].timestampOk && d1[0].timestampTime.isValid());
                    KONTROL(qAbs(d1[0].timestampTime.secsTo(QDateTime::currentDateTimeUtc())) < 120);
                    KONTROL(!d1[0].ltv);   // henüz iptal bilgisi gömülü değil
                }
                {
                    QFile f(sertifikali);
                    f.open(QIODevice::ReadOnly);
                    const QByteArray ham = f.readAll();
                    KONTROL(ham.contains("/DocMDP") && ham.contains("/Perms"));
                }
                // sertifikalama ilk imza olmalı
                bool reddedildi = false;
                try {
                    sig::SignOptions so2;
                    so2.certify = 1;
                    sig::signNew(b1, 1, QRectF(50, 650, 200, 70), kaynak, so2, tmp.filePath(QStringLiteral("b4_red.pdf")));
                } catch (const std::exception &) {
                    reddedildi = true;
                }
                KONTROL(reddedildi);
                // sertifikalı belgeye ikinci (onay) imzası
                sig::SignOptions so3;
                so3.reason = QStringLiteral("ikinci");
                const QString iki = tmp.filePath(QStringLiteral("b4_iki.pdf"));
                KONTROL(sig::verifyAll(b1).size() == 1);   // reddedilen deneme boş alan bırakmamalı
                sig::signNew(b1, 1, QRectF(50, 650, 200, 70), kaynak, so3, iki);
                Document b2;
                b2.open(iki);
                const QList<sig::SigStatus> d2 = sig::verifyAll(b2);
                for (const auto &x : d2)
                    std::fprintf(stderr, "d2: %s sayfa=%d imzali=%d dig=%d chg=%d lvl=%d | %s\n", qPrintable(x.field), x.page, x.isSigned, x.digestOk, x.changedAfter, x.certifyLevel, qPrintable(x.digestText));
                KONTROL(d2.size() == 2 && d2[0].digestOk && d2[1].digestOk && d2[0].certifyLevel == 2 && d2[1].certifyLevel == 0);

                // --- LTV (OCSP yolu) ---
                Document l0;
                l0.open(sertifikali);
                sig::LtvOptions lo;
                lo.http = http;
                lo.tsaUrl = QStringLiteral("http://tsa.test/");
                const QString ltvYol = tmp.filePath(QStringLiteral("b4_ltv.pdf"));
                const sig::LtvReport lr = sig::addValidationInfo(l0, lo, ltvYol);
                KONTROL(lr.signatures == 1 && lr.certs >= 2 && lr.ocsps >= 1 && lr.timestamped);
                for (const QString &u : lr.warnings)
                    std::fprintf(stderr, "LTV uyarı: %s\n", qPrintable(u));
                Document l1;
                l1.open(ltvYol);
                const QList<sig::SigStatus> dl = sig::verifyAll(l1);
                KONTROL(dl.size() == 2);
                for (const auto &x : dl)
                    std::fprintf(stderr, "dl: %s dts=%d dig=%d tsok=%d tt=%s signer=%s | %s | %s\n", qPrintable(x.field), x.isDocTimestamp, x.digestOk, x.timestampOk,
                                 qPrintable(x.timestampTime.toString()), qPrintable(x.signer), qPrintable(x.digestText), qPrintable(x.timestampText));
                if (dl.size() == 2) {
                    KONTROL(dl[0].digestOk && dl[0].changedAfter && dl[0].ltv && dl[0].ltvMissing == 0 && !dl[0].revoked);
                    KONTROL(dl[1].isDocTimestamp && dl[1].timestampOk && dl[1].digestOk && dl[1].timestampTime.isValid());
                    KONTROL(dl[1].signer == QStringLiteral("Deneme Zaman Damgasi"));
                }
                const QString rapor = sig::verificationReportHtml(l1, dl);
                KONTROL(rapor.contains("Mehmet Kaya") && rapor.contains("Sertifikalı belge") && rapor.contains("belge zaman damgası") &&
                        rapor.contains("Uzun süreli doğrulama"));
                // zaman damgasından sonra kurcalama
                {
                    QFile f(ltvYol);
                    f.open(QIODevice::ReadOnly);
                    QByteArray ham = f.readAll();
                    f.close();
                    const int yer = int(ham.indexOf("/Producer"));
                    if (yer > 0)
                        ham[yer + 1] = ham[yer + 1] == 'a' ? 'b' : 'a';
                    else
                        ham[200] = ham[200] == ' ' ? '\n' : ' ';
                    yaz(tmp.filePath(QStringLiteral("b4_bozuk.pdf")), ham);
                    Document bz;
                    bz.open(tmp.filePath(QStringLiteral("b4_bozuk.pdf")));
                    const QList<sig::SigStatus> db = sig::verifyAll(bz);
                    KONTROL(!db.isEmpty() && (!db[0].digestOk || (db.size() > 1 && !db[1].digestOk)));
                }

                // --- LTV (OCSP yok: CRL yolu) ---
                ocspKapali = true;
                Document c0;
                c0.open(sertifikali);
                sig::LtvOptions lo2 = lo;
                lo2.timestamp = false;
                const sig::LtvReport lr2 = sig::addValidationInfo(c0, lo2, tmp.filePath(QStringLiteral("b4_crl.pdf")));
                KONTROL(lr2.ocsps == 0 && lr2.crls >= 1 && !lr2.timestamped);
                Document c1;
                c1.open(tmp.filePath(QStringLiteral("b4_crl.pdf")));
                const QList<sig::SigStatus> dc = sig::verifyAll(c1);
                KONTROL(dc.size() == 1 && dc[0].ltv && dc[0].digestOk);

                // --- yalnızca belge zaman damgası ---
                Document z0;
                z0.open(sertifikali);
                const QString zYol = tmp.filePath(QStringLiteral("b4_zd.pdf"));
                sig::addDocumentTimestamp(z0, QStringLiteral("http://tsa.test/"), http, zYol);
                Document z1;
                z1.open(zYol);
                const QList<sig::SigStatus> dz = sig::verifyAll(z1);
                KONTROL(dz.size() == 2 && dz[1].isDocTimestamp && dz[1].timestampOk && dz[0].digestOk);

                // --- iptal edilmiş sertifika ---
                ocspKapali = false;
                openssl({"ca", "-config", "openssl.cnf", "-revoke", "leaf.crt"});
                Document r0;
                r0.open(sertifikali);
                const sig::LtvReport lr3 = sig::addValidationInfo(r0, lo2, tmp.filePath(QStringLiteral("b4_iptal.pdf")));
                bool iptalUyari = false;
                for (const QString &u : lr3.warnings)
                    iptalUyari = iptalUyari || u.contains(QStringLiteral("İPTAL"));
                KONTROL(iptalUyari);
                Document r1;
                r1.open(tmp.filePath(QStringLiteral("b4_iptal.pdf")));
                const QList<sig::SigStatus> dr = sig::verifyAll(r1);
                KONTROL(dr.size() == 1 && dr[0].revoked && dr[0].digestOk);
                // zaman damgası sunucusu yanıt vermezse anlaşılır hata
                bool hataVerdi = false;
                try {
                    Document h0;
                    h0.open(sertifikali);
                    sig::addDocumentTimestamp(h0, QStringLiteral("http://yok.test/"), http, tmp.filePath(QStringLiteral("b4_hata.pdf")));
                } catch (const std::exception &e) {
                    hataVerdi = QString::fromUtf8(e.what()).contains(QStringLiteral("yanıt"));
                }
                KONTROL(hataVerdi);
            }
        }
    } catch (const std::exception &e) {
        std::fprintf(stderr, "İSTİSNA: %s\n", e.what());
        ++g_hata;
    }
    if (g_hata) {
        std::fprintf(stderr, "%d TEST BAŞARISIZ\n", g_hata);
        return 1;
    }
    std::printf("TÜM EK TESTLER GEÇTİ\n");
    return 0;
}
