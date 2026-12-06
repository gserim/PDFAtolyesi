// Ana pencere: yerleşim (N-up, kitapçık, poster), görsel karşılaştırma, barkod, ekler/katmanlar/özellikler
// panelleri, form betikleri, belge betikleri, toplu işlem ve yazım denetimi.
#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDialog>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QRegularExpression>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include "core/Barcode.h"
#include "core/Batch.h"
#include "core/DocExtras.h"
#include "core/Forms.h"
#include "core/Layout.h"
#include "core/PageOps.h"
#include "core/Convert.h"
#include "core/ScanClean.h"
#include "core/Scanner.h"
#include <QTemporaryDir>
#include "core/Spell.h"
#include "core/VisualCompare.h"
#include "ui/Dialogs.h"
#include "ui/DocumentTab.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/SidePanels.h"

namespace pa::ui {

using K = QKeySequence;

namespace {

const double MM = 72.0 / 25.4;

Field sayfaAlani(const QString &deger = {})
{
    return {Field::Text, QStringLiteral("sayfalar"), QObject::tr("Sayfalar"), deger, {},
            QObject::tr("Boş bırakın = tüm sayfalar. Örnek: 1-3, 5, 8-, tek, çift")};
}

QStringList kagitlar() { return {QStringLiteral("A4"), QStringLiteral("A3"), QStringLiteral("A5"), QStringLiteral("Letter"), QStringLiteral("Legal")}; }

QSizeF kagitBoyu(const QString &ad, bool yatay)
{
    QSizeF s(595.28, 841.89);
    if (ad == QLatin1String("A3")) s = QSizeF(841.89, 1190.55);
    else if (ad == QLatin1String("A5")) s = QSizeF(419.53, 595.28);
    else if (ad == QLatin1String("Letter")) s = QSizeF(612, 792);
    else if (ad == QLatin1String("Legal")) s = QSizeF(612, 1008);
    return yatay ? QSizeF(s.height(), s.width()) : s;
}

QStringList konumlar()
{
    return {QObject::tr("Alt sağ"), QObject::tr("Alt orta"), QObject::tr("Alt sol"), QObject::tr("Üst sağ"), QObject::tr("Üst orta"),
            QObject::tr("Üst sol")};
}

// ---------------------------------------------------------------- toplu işlem adım formları
std::vector<Field> adimAlanlari(const QString &k)
{
    using F = Field;
    auto T = [](const char *s) { return QObject::tr(s); };
    auto L = [](const char *s) { return QString::fromLatin1(s); };
    if (k == L("filigran"))
        return {{F::Text, L("metin"), T("Metin"), T("GİZLİ")},
                {F::File, L("resim"), T("Ya da resim (doluysa metin yok sayılır)"), QString(), {T("Resimler (*.png *.jpg *.jpeg *.bmp)")}},
                {F::Real, L("boyut"), T("Yazı boyutu"), 72, {}, {}, 6, 400},
                {F::Color, L("renk"), T("Renk"), QColor(200, 30, 30)},
                {F::Real, L("opaklik"), T("Opaklık (%)"), 25, {}, {}, 1, 100},
                {F::Real, L("aci"), T("Açı"), 45, {}, {}, -180, 180},
                {F::Real, L("olcek"), T("Resim ölçeği (%)"), 50, {}, {}, 1, 400},
                {F::Check, L("arka"), T("İçeriğin arkasına koy"), false},
                sayfaAlani()};
    if (k == L("sayfa_no"))
        return {{F::Text, L("bicim"), T("Biçim"), T("Sayfa <<sayfa>> / <<toplam>>")},
                {F::Choice, L("konum"), T("Konum"), konumlar().value(1), konumlar()},
                {F::Real, L("boyut"), T("Yazı boyutu"), 10, {}, {}, 4, 72},
                {F::Integer, L("bas"), T("Başlangıç numarası"), 1, {}, {}, 0, 100000},
                sayfaAlani()};
    if (k == L("ust_alt"))
        return {{F::Text, L("us"), T("Üst sol"), QString()}, {F::Text, L("uo"), T("Üst orta"), QString()}, {F::Text, L("ug"), T("Üst sağ"), QString()},
                {F::Text, L("as"), T("Alt sol"), QString()}, {F::Text, L("ao"), T("Alt orta"), T("Sayfa <<sayfa>> / <<toplam>>")},
                {F::Text, L("ag"), T("Alt sağ"), QString()},
                {F::Real, L("boyut"), T("Yazı boyutu"), 10, {}, {}, 4, 72},
                {F::Color, L("renk"), T("Renk"), QColor(Qt::black)},
                {F::Integer, L("bas"), T("Başlangıç numarası"), 1, {}, {}, 0, 100000},
                sayfaAlani()};
    if (k == L("bates"))
        return {{F::Text, L("on"), T("Ön ek"), QString()}, {F::Text, L("son"), T("Son ek"), QString()},
                {F::Integer, L("bas"), T("Başlangıç"), 1, {}, {}, 0, 100000000},
                {F::Integer, L("hane"), T("Hane sayısı"), 6, {}, {}, 1, 12},
                {F::Choice, L("konum"), T("Konum"), konumlar().value(0), konumlar()},
                {F::Real, L("boyut"), T("Yazı boyutu"), 10, {}, {}, 4, 72}, sayfaAlani()};
    if (k == L("resim_sikistir"))
        return {{F::Integer, L("dpi"), T("En çok DPI"), 150, {}, {}, 36, 600}, {F::Integer, L("kalite"), T("JPEG kalitesi"), 75, {}, {}, 10, 100}};
    if (k == L("ocr"))
        return {{F::Choice, L("dil"), T("Dil"), QStringLiteral("tur+eng"), {QStringLiteral("tur+eng"), QStringLiteral("tur"), QStringLiteral("eng")}},
                {F::Integer, L("dpi"), T("Çözünürlük (DPI)"), 300, {}, {}, 100, 600},
                {F::Check, L("atla"), T("Zaten metni olan sayfaları atla"), true}, sayfaAlani()};
    if (k == L("karart"))
        return {{F::Text, L("desenler"), T("Aranacaklar (virgülle ayırın)"), QString(), {},
                 T("Hazır desen adları da yazılabilir (ör. TC Kimlik No, E-posta, IBAN)")},
                {F::Check, L("regex"), T("Düzenli ifade olarak yorumla"), false}, sayfaAlani()};
    if (k == L("temizle"))
        return {{F::Check, L("meta"), T("Meta veriler"), true}, {F::Check, L("js"), T("Betikler"), true},
                {F::Check, L("ek"), T("Gömülü dosyalar"), true}, {F::Check, L("kucuk"), T("Küçük resimler"), true},
                {F::Check, L("ozel"), T("Uygulamaya özel veriler"), true}, {F::Check, L("yorum"), T("Yorumlar"), false},
                {F::Check, L("bag"), T("Bağlantılar"), false}, {F::Check, L("katman"), T("Gizli katmanlar"), false},
                {F::Check, L("form"), T("Form alanları"), false}};
    if (k == L("dondur"))
        return {{F::Choice, L("aci"), T("Açı"), QStringLiteral("90"), {QStringLiteral("90"), QStringLiteral("180"), QStringLiteral("270")}}, sayfaAlani()};
    if (k == L("sayfa_sil") || k == L("sayfa_sec"))
        return {{F::Text, L("sayfalar"), k == L("sayfa_sil") ? T("Silinecek sayfalar") : T("Tutulacak sayfalar"), QString(), {},
                 T("Örnek: 1-3, 5, 8-, tek, çift")}};
    if (k == L("kirp_oto"))
        return {{F::Real, L("pay"), T("Kenar payı (punto)"), 14, {}, {}, 0, 100}, sayfaAlani()};
    if (k == L("meta"))
        return {{F::Text, L("baslik"), T("Başlık"), QString()}, {F::Text, L("yazar"), T("Yazar"), QString()},
                {F::Text, L("konu"), T("Konu"), QString()}, {F::Text, L("anahtar"), T("Anahtar sözcükler"), QString()}};
    if (k == L("parola"))
        return {{F::Password, L("kullanici"), T("Açma parolası"), QString()}, {F::Password, L("sahip"), T("Sahip parolası (boşsa aynı)"), QString()}};
    if (k == L("optimize"))
        return {{F::Check, L("kucult"), T("Kullanılmayan nesneleri temizle"), true}, {F::Check, L("hizli_web"), T("Hızlı web görüntüleme"), false}};
    if (k == L("aktar"))
        return {{F::Choice, L("bicim"), T("Biçim"), QStringLiteral("docx"),
                 {QStringLiteral("docx"), QStringLiteral("odt"), QStringLiteral("xlsx"), QStringLiteral("pptx"), QStringLiteral("txt"),
                  QStringLiteral("html"), QStringLiteral("md"), QStringLiteral("pdfa"), QStringLiteral("png"), QStringLiteral("jpg"),
                  QStringLiteral("tiff")}},
                {F::Integer, L("dpi"), T("Resim DPI (resim/pptx için)"), 150, {}, {}, 36, 600}};
    return {};
}

// Mevcut ayarları form varsayılanına işler
void varsayilanlariUygula(std::vector<Field> &f, const QVariantMap &m)
{
    for (Field &a : f) {
        if (!m.contains(a.key))
            continue;
        const QVariant v = m.value(a.key);
        if (a.type == Field::Color)
            a.value = QColor(v.toString());
        else if (a.key == QLatin1String("konum"))
            a.value = konumlar().value(v.toInt());
        else if (a.key == QLatin1String("desenler"))
            a.value = v.toStringList().join(QStringLiteral(", "));
        else if (a.type == Field::Choice)
            a.value = v.toString();
        else
            a.value = v;
    }
}

QVariantMap adimAyarlari(const QVariantMap &v)
{
    QVariantMap r;
    for (auto it = v.begin(); it != v.end(); ++it) {
        if (it.key().startsWith(QLatin1String("__")))
            continue;
        if (it.value().metaType().id() == QMetaType::QColor)
            r.insert(it.key(), it.value().value<QColor>().name());
        else if (it.key() == QLatin1String("konum"))
            r.insert(it.key(), qMax(0, konumlar().indexOf(it.value().toString())));
        else if (it.key() == QLatin1String("aci") && it.value().typeId() == QMetaType::QString)
            r.insert(it.key(), it.value().toInt());
        else if (it.key() == QLatin1String("desenler")) {
            QStringList l;
            for (const QString &s : it.value().toString().split(QRegularExpression(QStringLiteral("[,\\n]")), Qt::SkipEmptyParts))
                l << s.trimmed();
            r.insert(it.key(), l);
        } else
            r.insert(it.key(), it.value());
    }
    return r;
}

} // namespace

// ================================================================ eylemler

void MainWindow::buildExtraActions()
{
    auto T = [this] { return tab(); };

    // ---- paneller ----
    m_props = new PropertiesPanel;
    m_dockProps = new QDockWidget(tr("Özellikler"), this);
    m_dockProps->setObjectName(QStringLiteral("dock_ozellikler"));
    m_dockProps->setWidget(m_props);
    m_dockProps->setMinimumWidth(260);
    addDockWidget(Qt::RightDockWidgetArea, m_dockProps);
    m_dockProps->hide();
    m_attach = new AttachmentsPanel;
    m_dockAttach = new QDockWidget(tr("Ekler"), this);
    m_dockAttach->setObjectName(QStringLiteral("dock_ekler"));
    m_dockAttach->setWidget(m_attach);
    m_dockAttach->setMinimumWidth(260);
    addDockWidget(Qt::RightDockWidgetArea, m_dockAttach);
    m_layers = new LayersPanel;
    m_dockLayers = new QDockWidget(tr("Katmanlar"), this);
    m_dockLayers->setObjectName(QStringLiteral("dock_katmanlar"));
    m_dockLayers->setWidget(m_layers);
    m_dockLayers->setMinimumWidth(260);
    addDockWidget(Qt::RightDockWidgetArea, m_dockLayers);
    tabifyDockWidget(m_dockProps, m_dockAttach);
    tabifyDockWidget(m_dockAttach, m_dockLayers);
    m_dockAttach->hide();
    m_dockLayers->hide();

    auto panel = [this](QDockWidget *d, const QString &id, const QString &text, const QString &ikon) {
        QAction *x = d->toggleViewAction();
        x->setText(text);
        x->setIcon(icon(ikon));
        m_actions.insert(id, x);
    };
    panel(m_dockProps, QStringLiteral("ozellik_paneli"), tr("Özellikler Paneli"), QStringLiteral("sliders-h"));
    panel(m_dockAttach, QStringLiteral("ekler_paneli"), tr("Ekler"), QStringLiteral("paperclip"));
    panel(m_dockLayers, QStringLiteral("katmanlar_paneli"), tr("Katmanlar"), QStringLiteral("layer-group"));
    act(QStringLiteral("ek_ekle"), tr("Belgeye Dosya Ekle"), QStringLiteral("paperclip"), [this] {
        m_dockAttach->show();
        m_dockAttach->raise();
        m_attach->addFiles();
    });

    // ---- yerleşim ----
    act(QStringLiteral("nup"), tr("Bir Kâğıda Çok Sayfa"), QStringLiteral("th-large"), [this] { layoutDialog(0); });
    act(QStringLiteral("kitapcik"), tr("Kitapçık"), QStringLiteral("book-open"), [this] { layoutDialog(1); });
    act(QStringLiteral("poster"), tr("Poster (Parçalara Böl)"), QStringLiteral("expand"), [this] { layoutDialog(2); });
    act(QStringLiteral("gorsel_karsilastir"), tr("Görsel Karşılaştır"), QStringLiteral("adjust"), [this] { visualCompare(); });
    act(QStringLiteral("barkod"), tr("Barkod / QR Ekle"), QStringLiteral("qrcode"), [this] { insertBarcode(); });

    // ---- form betikleri ----
    act(QStringLiteral("alan_betik"), tr("Alan Betikleri"), QStringLiteral("code"), [this] { fieldScriptDialog(); });
    act(QStringLiteral("sekme_sirasi"), tr("Sekme Sırası"), QStringLiteral("list-ol"), [this] { tabOrderDialog(); });
    act(QStringLiteral("belge_js"), tr("Belge JavaScript"), QStringLiteral("file-code"), [this] { documentScripts(); });
    act(QStringLiteral("tara"), tr("Tarayıcıdan Tara"), QStringLiteral("print"), [this] { scanFromScanner(); }, {K(QStringLiteral("Ctrl+Shift+S"))}, false);
    act(QStringLiteral("tarama_iyilestir"), tr("Taramayı İyileştir"), QStringLiteral("magic"), [this] { enhanceScans(); });
    act(QStringLiteral("toplu"), tr("Toplu İşlem"), QStringLiteral("layer-group"), [this] { batchDialog(); }, {K(QStringLiteral("Ctrl+Shift+B"))}, false);
    act(QStringLiteral("yazim"), tr("Yazım Denetimi"), QStringLiteral("spell-check"), [this] { spellCheck(); }, {K(Qt::Key_F7)});
    Q_UNUSED(T);
}

// ================================================================ N-up / kitapçık / poster

void MainWindow::layoutDialog(int mode)
{
    DocumentTab *t = tab();
    if (!t)
        return;
    const QStringList yonler = {tr("Otomatik (yatay)"), tr("Dikey")};
    std::vector<Field> f;
    QString baslik;
    QString aciklama;
    if (mode == 0) {
        baslik = tr("Bir Kâğıda Çok Sayfa (N-up)");
        aciklama = tr("Sonuç yeni bir PDF olur; özgün belge değişmez. Sayfalar vektör olarak yerleştirilir.");
        f = {{Field::Integer, QStringLiteral("sutun"), tr("Yan yana sayfa"), 2, {}, {}, 1, 8},
             {Field::Integer, QStringLiteral("satir"), tr("Alt alta sayfa"), 1, {}, {}, 1, 8},
             {Field::Choice, QStringLiteral("kagit"), tr("Kâğıt"), QStringLiteral("A4"), kagitlar()},
             {Field::Choice, QStringLiteral("yon"), tr("Yön"), yonler.value(0), yonler},
             {Field::Real, QStringLiteral("kenar"), tr("Kenar boşluğu (mm)"), 6, {}, {}, 0, 50},
             {Field::Real, QStringLiteral("aralik"), tr("Sayfa arası (mm)"), 3, {}, {}, 0, 50},
             {Field::Check, QStringLiteral("cerceve"), tr("Her sayfaya çerçeve çiz"), true},
             {Field::Check, QStringLiteral("sutunsal"), tr("Önce sütunları doldur"), false},
             {Field::Check, QStringLiteral("rtl"), tr("Sağdan sola"), false},
             sayfaAlani()};
    } else if (mode == 1) {
        baslik = tr("Kitapçık");
        aciklama = tr("Sayfalar, ortadan katlanıp zımbalanabilecek şekilde iki yüzlü yazdırılmak üzere yeniden sıralanır "
                      "(sayfa sayısı 4'ün katına boş sayfayla tamamlanır). Yazıcıda “kısa kenardan çevir” seçin.");
        f = {{Field::Choice, QStringLiteral("kagit"), tr("Açık kâğıt"), QStringLiteral("A4"), kagitlar()},
             {Field::Real, QStringLiteral("kenar"), tr("Kenar boşluğu (mm)"), 4, {}, {}, 0, 50},
             {Field::Real, QStringLiteral("aralik"), tr("Katlama boşluğu (mm)"), 0, {}, {}, 0, 50},
             {Field::Check, QStringLiteral("cerceve"), tr("Çerçeve çiz"), false},
             {Field::Check, QStringLiteral("rtl"), tr("Sağdan sola cilt"), false},
             sayfaAlani()};
    } else {
        baslik = tr("Poster");
        aciklama = tr("Geçerli sayfa, birden çok kâğıda bölünerek büyütülür; yapıştırmak için bindirme payı ve kırpma işaretleri eklenir.");
        f = {{Field::Integer, QStringLiteral("sutun"), tr("Yatay parça sayısı"), 2, {}, {}, 1, 10},
             {Field::Integer, QStringLiteral("satir"), tr("Dikey parça sayısı"), 2, {}, {}, 1, 10},
             {Field::Choice, QStringLiteral("kagit"), tr("Kâğıt"), QStringLiteral("A4"), kagitlar()},
             {Field::Real, QStringLiteral("bindirme"), tr("Bindirme (mm)"), 5, {}, {}, 0, 30},
             {Field::Check, QStringLiteral("isaret"), tr("Kırpma işaretleri"), true},
             {Field::Integer, QStringLiteral("sayfa"), tr("Sayfa"), t->currentPage() + 1, {}, {}, 1, double(qMax(1, t->doc().pageCount()))}};
    }
    f.push_back({Field::SaveFile, QStringLiteral("cikti"), tr("Çıktı dosyası"),
                 QFileInfo(t->doc().path().isEmpty() ? QDir::home().filePath(t->suggestedName()) : t->doc().path()).absoluteDir().filePath(
                     QFileInfo(t->suggestedName()).completeBaseName() + (mode == 0 ? tr("_cok_sayfa.pdf") : mode == 1 ? tr("_kitapcik.pdf") : tr("_poster.pdf"))),
                 {tr("PDF (*.pdf)")}});
    const QVariantMap v = askForm(this, baslik, f, aciklama, 500);
    if (v.isEmpty() || v.value(QStringLiteral("cikti")).toString().isEmpty())
        return;
    const QString cikti = v.value(QStringLiteral("cikti")).toString();
    if (QFileInfo(cikti).absoluteFilePath() == QFileInfo(t->doc().path()).absoluteFilePath()) {
        warn(this, tr("Çıktı, açık belgenin üzerine yazamaz. Başka bir dosya adı seçin."));
        return;
    }
    const QString kagit = v.value(QStringLiteral("kagit")).toString();
    const bool dikey = v.value(QStringLiteral("yon")).toString() == yonler.value(1);
    bool ok = false;
    try {
        if (mode == 0) {
            layout::NUpOptions o;
            o.cols = v[QStringLiteral("sutun")].toInt();
            o.rows = v[QStringLiteral("satir")].toInt();
            o.sheet = kagitBoyu(kagit, !dikey);
            o.margin = v[QStringLiteral("kenar")].toDouble() * MM;
            o.gap = v[QStringLiteral("aralik")].toDouble() * MM;
            o.border = v[QStringLiteral("cerceve")].toBool();
            o.byColumns = v[QStringLiteral("sutunsal")].toBool();
            o.rightToLeft = v[QStringLiteral("rtl")].toBool();
            const QList<int> sayfalar = askPages(v);
            ok = runWithProgress(tr("Sayfalar yerleştiriliyor…"), [&](auto &ilerleme) { layout::nup(t->doc(), sayfalar, o, cikti, ilerleme); });
        } else if (mode == 1) {
            layout::BookletOptions o;
            o.sheet = kagitBoyu(kagit, true);
            o.margin = v[QStringLiteral("kenar")].toDouble() * MM;
            o.gap = v[QStringLiteral("aralik")].toDouble() * MM;
            o.border = v[QStringLiteral("cerceve")].toBool();
            o.rightToLeft = v[QStringLiteral("rtl")].toBool();
            const QList<int> sayfalar = askPages(v);
            ok = runWithProgress(tr("Kitapçık hazırlanıyor…"), [&](auto &ilerleme) { layout::booklet(t->doc(), sayfalar, o, cikti, ilerleme); });
        } else {
            layout::PosterOptions o;
            o.cols = v[QStringLiteral("sutun")].toInt();
            o.rows = v[QStringLiteral("satir")].toInt();
            o.sheet = kagitBoyu(kagit, false);
            o.overlap = v[QStringLiteral("bindirme")].toDouble() * MM;
            o.marks = v[QStringLiteral("isaret")].toBool();
            const int sayfa = v[QStringLiteral("sayfa")].toInt() - 1;
            ok = runWithProgress(tr("Poster hazırlanıyor…"), [&](auto &) { layout::poster(t->doc(), sayfa, o, cikti); });
        }
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    if (ok)
        openResult(cikti, mode == 0 ? tr("Sayfalar yerleştirildi.") : mode == 1 ? tr("Kitapçık hazır. Çift taraflı yazdırın.") : tr("Poster hazır."));
}

// ================================================================ görsel karşılaştırma

void MainWindow::visualCompare()
{
    DocumentTab *t = tab();
    if (!t)
        return;
    const QStringList kipler = {tr("Üst üste (eski kırmızı, yeni yeşil)"), tr("Yan yana (eski | yeni | fark)"), tr("Yalnızca fark")};
    const QFileInfo fi(t->doc().path().isEmpty() ? QDir::home().filePath(t->suggestedName()) : t->doc().path());
    const QVariantMap v = askForm(
        this, tr("Görsel Karşılaştırma"),
        {{Field::File, QStringLiteral("eski"), tr("ESKİ sürüm"), QString(), {tr("PDF (*.pdf)")}},
         {Field::Choice, QStringLiteral("kip"), tr("Görünüm"), kipler.value(0), kipler},
         {Field::Integer, QStringLiteral("dpi"), tr("Çözünürlük (DPI)"), 110, {}, {}, 40, 300},
         {Field::SaveFile, QStringLiteral("cikti"), tr("Sonuç dosyası"), fi.absoluteDir().filePath(fi.completeBaseName() + tr("_fark.pdf")), {tr("PDF (*.pdf)")}}},
        tr("Açık belge YENİ sürüm sayılır. Metin değişiklikleri kadar çizim, resim ve yerleşim farkları da bulunur."), 520);
    if (v.isEmpty() || v[QStringLiteral("eski")].toString().isEmpty() || v[QStringLiteral("cikti")].toString().isEmpty())
        return;
    Document eski;
    eski.setJournalEnabled(false);
    try {
        eski.open(v[QStringLiteral("eski")].toString());
        if (eski.needsPassword()) {
            bool ok = false;
            const QString p = askPassword(this, QFileInfo(v[QStringLiteral("eski")].toString()).fileName(), &ok);
            if (!ok || !eski.authenticate(p))
                return;
        }
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    const QString cikti = v[QStringLiteral("cikti")].toString();
    const int kip = kipler.indexOf(v[QStringLiteral("kip")].toString());
    QList<vcompare::PageResult> sonuc;
    try {
        if (!runWithProgress(tr("Sayfalar karşılaştırılıyor…"), [&](auto &ilerleme) {
                sonuc = vcompare::compareToPdf(eski, t->doc(), vcompare::Mode(qMax(0, kip)), v[QStringLiteral("dpi")].toInt(), cikti, ilerleme);
            }))
            return;
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    int farkli = 0;
    for (const auto &r : sonuc)
        if (r.onlyOld || r.onlyNew || r.changedPercent > 0.01)
            ++farkli;
    openResult(cikti, farkli ? tr("%1 / %2 sayfada görsel fark var.").arg(farkli).arg(sonuc.size()) : tr("Görsel fark bulunamadı."));
}

// ================================================================ barkod

void MainWindow::insertBarcode()
{
    DocumentTab *t = tab();
    if (!t)
        return;
    const QStringList tipler = {tr("QR kod"), tr("Code 128"), tr("Code 39"), tr("EAN-13")};
    const QStringList seviyeler = {tr("L (%7)"), tr("M (%15)"), tr("Q (%25)"), tr("H (%30)")};
    const QVariantMap v = askForm(
        this, tr("Barkod / QR Ekle"),
        {{Field::Choice, QStringLiteral("tur"), tr("Tür"), tipler.value(0), tipler},
         {Field::MultiLine, QStringLiteral("metin"), tr("İçerik"), QStringLiteral("https://")},
         {Field::Choice, QStringLiteral("seviye"), tr("QR hata düzeltme"), seviyeler.value(1), seviyeler},
         {Field::Integer, QStringLiteral("yukseklik"), tr("Çubuk yüksekliği (1B kodlar)"), 0, {}, {}, 0, 600},
         {Field::Check, QStringLiteral("yazi"), tr("Altına metni yaz (1B kodlar)"), true}},
        tr("Oluşturulan resim, sayfada tıklayarak ya da alan çizerek yerleştirilir. EAN-13 için 12 ya da 13 hane girin."), 500);
    if (v.isEmpty())
        return;
    const auto tur = barcode::Type(qMax(0, tipler.indexOf(v[QStringLiteral("tur")].toString())));
    const QString metin = v[QStringLiteral("metin")].toString().trimmed();
    QString hata;
    if (metin.isEmpty() || !barcode::valid(tur, metin, &hata)) {
        warn(this, hata.isEmpty() ? tr("İçerik boş olamaz.") : hata);
        return;
    }
    try {
        m_pendingImage = barcode::render(tur, metin, 6, barcode::QrLevel(qMax(0, seviyeler.indexOf(v[QStringLiteral("seviye")].toString()))),
                                         v[QStringLiteral("yukseklik")].toInt(), v[QStringLiteral("yazi")].toBool());
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    if (QAction *x = a(QStringLiteral("resim_yerlestir"))) {
        x->setChecked(true);
        x->trigger();
    }
    showStatus(tr("Barkod hazır — sayfada tıklayın ya da yerleştireceğiniz alanı çizin."), 6000);
}

// ================================================================ form betikleri

void MainWindow::fieldScriptDialog()
{
    DocumentTab *t = tab();
    if (!t)
        return;
    QList<forms::FieldInfo> alanlar;
    for (const auto &fi : forms::listAll(t->doc()))
        if (fi.type == forms::FieldType::Text || fi.type == forms::FieldType::Date || fi.type == forms::FieldType::ComboBox)
            alanlar.append(fi);
    if (alanlar.isEmpty()) {
        info(this, tr("Belgede metin ya da açılır liste alanı yok. Önce Form sekmesinden alan ekleyin."));
        return;
    }
    QStringList adlar;
    for (const auto &fi : alanlar)
        adlar << tr("%1 — sayfa %2").arg(fi.name).arg(fi.page + 1);
    bool ok = false;
    const QString secim = QInputDialog::getItem(this, tr("Alan Betikleri"), tr("Alan:"), adlar, 0, false, &ok);
    if (!ok)
        return;
    const forms::FieldInfo alan = alanlar.at(adlar.indexOf(secim));
    forms::FieldScript s;
    try {
        s = forms::script(t->doc(), alan.page, alan.id);
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    using FS = forms::FieldScript;
    const QStringList bicimler = {tr("Yok"), tr("Sayı"), tr("Yüzde"), tr("Tarih"), tr("Saat"), tr("Özel (posta kodu, telefon…)"), tr("Özel betik")};
    const QStringList ayraclar = {tr("1,234.56"), tr("1234.56"), tr("1.234,56"), tr("1234,56")};
    const QStringList eksiler = {tr("Eksi işareti"), tr("Kırmızı"), tr("Parantez"), tr("Kırmızı parantez")};
    const QStringList tarihler = {QStringLiteral("dd.mm.yyyy"), QStringLiteral("dd/mm/yyyy"), QStringLiteral("mm/dd/yyyy"),
                                  QStringLiteral("yyyy-mm-dd"), QStringLiteral("d mmmm yyyy"), QStringLiteral("dd mmm yyyy"), QStringLiteral("d.m.yy")};
    const QStringList saatler = {QStringLiteral("HH:MM"), QStringLiteral("h:MM tt"), QStringLiteral("HH:MM:ss"), QStringLiteral("h:MM:ss tt")};
    const QStringList ozeller = {tr("Posta kodu"), tr("Posta kodu + 4"), tr("Telefon numarası"), tr("SSN")};
    const QStringList hesaplar = {tr("Yok"), tr("Toplam"), tr("Çarpım"), tr("Ortalama"), tr("En küçük"), tr("En büyük"), tr("Özel betik")};
    const QVariantMap v = askForm(
        this, tr("Alan Betikleri — %1").arg(alan.name),
        {{Field::Section, QString(), tr("Biçim")},
         {Field::Choice, QStringLiteral("bicim"), tr("Biçim"), bicimler.value(int(s.format)), bicimler},
         {Field::Integer, QStringLiteral("ondalik"), tr("Ondalık basamak"), s.decimals, {}, {}, 0, 12},
         {Field::Choice, QStringLiteral("ayrac"), tr("Ayraçlar"), ayraclar.value(s.separator), ayraclar},
         {Field::Choice, QStringLiteral("eksi"), tr("Eksi sayılar"), eksiler.value(s.negative), eksiler},
         {Field::Text, QStringLiteral("para"), tr("Para birimi"), s.currency},
         {Field::Check, QStringLiteral("onde"), tr("Para birimi sayının önünde"), s.currencyPrepend},
         {Field::Choice, QStringLiteral("tarih"), tr("Tarih biçimi"), s.dateFormat, tarihler},
         {Field::Choice, QStringLiteral("saat"), tr("Saat biçimi"), s.timeFormat, saatler},
         {Field::Choice, QStringLiteral("ozel"), tr("Özel biçim türü"), ozeller.value(s.special), ozeller},
         {Field::MultiLine, QStringLiteral("ozelbicim"), tr("Özel biçim betiği"), s.customFormat},
         {Field::MultiLine, QStringLiteral("ozeltus"), tr("Tuş vuruşu betiği"), s.customKeystroke},
         {Field::Section, QString(), tr("Hesaplama")},
         {Field::Choice, QStringLiteral("hesap"), tr("Değer"), hesaplar.value(int(s.calc)), hesaplar},
         {Field::Text, QStringLiteral("hesapalan"), tr("Hesaba girecek alanlar (virgülle)"), s.calcFields.join(QStringLiteral(", "))},
         {Field::MultiLine, QStringLiteral("ozelhesap"), tr("Özel hesaplama betiği"), s.customCalc},
         {Field::Section, QString(), tr("Doğrulama")},
         {Field::Check, QStringLiteral("altvar"), tr("En küçük değer"), s.lowerLimit},
         {Field::Real, QStringLiteral("alt"), tr("En küçük"), s.lower, {}, {}, -1e12, 1e12},
         {Field::Check, QStringLiteral("ustvar"), tr("En büyük değer"), s.upperLimit},
         {Field::Real, QStringLiteral("ust"), tr("En büyük"), s.upper, {}, {}, -1e12, 1e12},
         {Field::MultiLine, QStringLiteral("ozeldog"), tr("Özel doğrulama betiği"), s.customValidate}},
        tr("Betikler Acrobat uyumludur; hesaplama alan adlarıyla (ör. Fiyat, Adet) yapılır. Hesaplanan alan salt okunur yapılmalıdır."), 560);
    if (v.isEmpty())
        return;
    FS n;
    n.format = FS::Format(qMax(0, bicimler.indexOf(v[QStringLiteral("bicim")].toString())));
    n.decimals = v[QStringLiteral("ondalik")].toInt();
    n.separator = qMax(0, ayraclar.indexOf(v[QStringLiteral("ayrac")].toString()));
    n.negative = qMax(0, eksiler.indexOf(v[QStringLiteral("eksi")].toString()));
    n.currency = v[QStringLiteral("para")].toString();
    n.currencyPrepend = v[QStringLiteral("onde")].toBool();
    n.dateFormat = v[QStringLiteral("tarih")].toString();
    n.timeFormat = v[QStringLiteral("saat")].toString();
    n.special = qMax(0, ozeller.indexOf(v[QStringLiteral("ozel")].toString()));
    n.customFormat = v[QStringLiteral("ozelbicim")].toString();
    n.customKeystroke = v[QStringLiteral("ozeltus")].toString();
    n.calc = FS::Calc(qMax(0, hesaplar.indexOf(v[QStringLiteral("hesap")].toString())));
    for (const QString &x : v[QStringLiteral("hesapalan")].toString().split(QLatin1Char(','), Qt::SkipEmptyParts))
        n.calcFields << x.trimmed();
    n.customCalc = v[QStringLiteral("ozelhesap")].toString();
    n.lowerLimit = v[QStringLiteral("altvar")].toBool();
    n.lower = v[QStringLiteral("alt")].toDouble();
    n.upperLimit = v[QStringLiteral("ustvar")].toBool();
    n.upper = v[QStringLiteral("ust")].toDouble();
    n.customValidate = v[QStringLiteral("ozeldog")].toString();
    if (n.calc != FS::Calc::None && n.calc != FS::Calc::Custom && n.calcFields.isEmpty()) {
        warn(this, tr("Hesaplama için en az bir alan adı yazın."));
        return;
    }
    t->run([&] { forms::setScript(t->doc(), alan.page, alan.id, n); }, tr("Alan betikleri kaydedildi."));
}

void MainWindow::tabOrderDialog()
{
    DocumentTab *t = tab();
    if (!t)
        return;
    if (forms::count(t->doc()) == 0) {
        info(this, tr("Belgede form alanı yok."));
        return;
    }
    const QStringList kipler = {tr("Satır sırası (soldan sağa, yukarıdan aşağı)"), tr("Sütun sırası (yukarıdan aşağı, soldan sağa)"),
                                tr("Belge yapısı"), tr("Belirtilmemiş (Acrobat varsayılanı)")};
    const QVariantMap v = askForm(this, tr("Sekme Sırası"),
                                  {{Field::Choice, QStringLiteral("kip"), tr("Sıralama"), kipler.value(0), kipler}, sayfaAlani()},
                                  tr("Tab tuşuyla alanlar arasında gezinme sırasını düzenler."), 520);
    if (v.isEmpty())
        return;
    const int i = kipler.indexOf(v[QStringLiteral("kip")].toString());
    const forms::TabMode kip = i == 0 ? forms::TabMode::Row : i == 1 ? forms::TabMode::Column : i == 2 ? forms::TabMode::Structure : forms::TabMode::Unspecified;
    const QList<int> sayfalar = askPages(v);
    t->run([&] {
        t->doc().edit("Sekme sırası", [&] {
            for (int p : sayfalar)
                forms::autoTabOrder(t->doc(), p, kip);
        });
    }, tr("Sekme sırası düzenlendi."));
}

// ================================================================ belge JavaScript

void MainWindow::documentScripts()
{
    DocumentTab *t = tab();
    if (!t)
        return;
    QDialog d(this);
    d.setWindowTitle(tr("Belge JavaScript"));
    d.resize(760, 480);
    auto *v = new QVBoxLayout(&d);
    auto *bol = new QSplitter;
    auto *liste = new QListWidget;
    auto *kod = new QPlainTextEdit;
    QFont mono(QStringLiteral("Consolas"));
    mono.setStyleHint(QFont::Monospace);
    kod->setFont(mono);
    kod->setTabStopDistance(28);
    bol->addWidget(liste);
    bol->addWidget(kod);
    bol->setStretchFactor(1, 1);
    v->addWidget(bol, 1);
    auto *bar = new QHBoxLayout;
    auto *yeni = new QPushButton(tr("Yeni…"));
    auto *kaydet = new QPushButton(tr("Kaydet"));
    auto *sil = new QPushButton(tr("Sil"));
    auto *kapat = new QPushButton(tr("Kapat"));
    for (auto *b : {yeni, kaydet, sil})
        bar->addWidget(b);
    bar->addStretch();
    bar->addWidget(kapat);
    v->addLayout(bar);
    auto *ipucu = new QLabel(tr("Belge düzeyi betikler belge açılırken çalışır; bir tetikleyiciye bağlı betikler ilgili olayda çalışır. "
                                "Yalnızca güvendiğiniz betikleri saklayın."));
    ipucu->setWordWrap(true);
    v->addWidget(ipucu);
    QList<docjs::Script> betikler;
    auto yenile = [&](int secili) {
        liste->clear();
        betikler = docjs::list(t->doc());
        for (const auto &s : betikler)
            liste->addItem(s.trigger == docjs::Script::Document ? tr("Belge: %1").arg(s.name) : docjs::triggerName(s.trigger));
        if (secili >= 0 && secili < liste->count())
            liste->setCurrentRow(secili);
        else
            kod->clear();
    };
    QObject::connect(liste, &QListWidget::currentRowChanged, &d, [&](int r) {
        kod->setPlainText(r >= 0 && r < betikler.size() ? betikler[r].code : QString());
    });
    QObject::connect(yeni, &QPushButton::clicked, &d, [&] {
        QStringList tetik = {tr("Belge betiği (açılışta)"), tr("Belge açılışı (OpenAction)"), tr("Kapanmadan önce"), tr("Kaydetmeden önce"),
                             tr("Kaydettikten sonra"), tr("Yazdırmadan önce"), tr("Yazdırdıktan sonra")};
        const QVariantMap f = askForm(&d, tr("Yeni Betik"),
                                      {{Field::Choice, QStringLiteral("tetik"), tr("Ne zaman"), tetik.value(0), tetik},
                                       {Field::Text, QStringLiteral("ad"), tr("Ad (belge betiği için)"), QStringLiteral("betik1")}});
        if (f.isEmpty())
            return;
        docjs::Script s;
        s.trigger = docjs::Script::Trigger(qMax(0, tetik.indexOf(f[QStringLiteral("tetik")].toString())));
        s.name = f[QStringLiteral("ad")].toString().trimmed();
        if (s.trigger == docjs::Script::Document && s.name.isEmpty()) {
            warn(&d, tr("Ad boş olamaz."));
            return;
        }
        if (t->run([&] { docjs::set(t->doc(), s); }))
            yenile(docjs::list(t->doc()).size() - 1);
    });
    QObject::connect(kaydet, &QPushButton::clicked, &d, [&] {
        const int r = liste->currentRow();
        if (r < 0)
            return;
        docjs::Script s = betikler[r];
        s.code = kod->toPlainText();
        if (t->run([&] { docjs::set(t->doc(), s); }, tr("Betik kaydedildi.")))
            yenile(r);
    });
    QObject::connect(sil, &QPushButton::clicked, &d, [&] {
        const int r = liste->currentRow();
        if (r < 0 || !confirm(&d, tr("Seçili betik silinsin mi?")))
            return;
        const docjs::Script s = betikler[r];
        if (t->run([&] { docjs::remove(t->doc(), s); }))
            yenile(-1);
    });
    QObject::connect(kapat, &QPushButton::clicked, &d, &QDialog::accept);
    yenile(0);
    d.exec();
}

// ================================================================ yazım denetimi

void MainWindow::spellCheck()
{
    DocumentTab *t = tab();
    if (!t)
        return;
    if (!spell::available()) {
        warn(this, tr("Bu sistemde yazım denetimi hizmeti bulunamadı. Windows 10 ve üstünde Ayarlar > Zaman ve Dil > Dil bölümünden "
                      "Türkçe dil paketini ekleyin."));
        return;
    }
    QStringList diller = spell::languages();
    if (diller.isEmpty()) {
        warn(this, tr("Yüklü yazım denetimi dili yok."));
        return;
    }
    const QString onceki = m_settings.value(QStringLiteral("yazim/dil"), QStringLiteral("tr-TR")).toString();
    const QVariantMap v = askForm(this, tr("Yazım Denetimi"),
                                  {{Field::Choice, QStringLiteral("dil"), tr("Dil"), diller.contains(onceki) ? onceki : diller.first(), diller}},
                                  tr("Yorum metinleri ve metin alanı değerleri denetlenir. Sayfanın kendi metni (PDF içeriği) değiştirilemez."), 440);
    if (v.isEmpty())
        return;
    const QString dil = v[QStringLiteral("dil")].toString();
    m_settings.setValue(QStringLiteral("yazim/dil"), dil);
    auto denetleyici = spell::create(dil);
    if (!denetleyici) {
        warn(this, tr("“%1” dili için denetleyici oluşturulamadı.").arg(dil));
        return;
    }
    int degisen = 0, atlanan = 0;
    QSet<QString> yoksayilan;
    for (int tur = 0; tur < 2000; ++tur) {
        QList<spell::Issue> sorunlar;
        try {
            sorunlar = spell::scanDocument(t->doc(), *denetleyici);
        } catch (const std::exception &e) {
            warn(this, QString::fromUtf8(e.what()));
            return;
        }
        // bu oturumda atlananları ele
        spell::Issue sorun;
        bool var = false;
        for (const auto &s : sorunlar) {
            const QString anahtar = QStringLiteral("%1/%2/%3").arg(s.id).arg(s.start).arg(s.word());
            if (!yoksayilan.contains(anahtar)) {
                sorun = s;
                var = true;
                break;
            }
        }
        if (!var)
            break;
        t->goTo(sorun.page);
        QDialog d(this);
        d.setWindowTitle(tr("Yazım Denetimi"));
        auto *l = new QVBoxLayout(&d);
        auto *baglam = new QLabel;
        QString metin = sorun.text.toHtmlEscaped();
        const QString once = sorun.text.left(sorun.start).toHtmlEscaped(), sonra = sorun.text.mid(sorun.start + sorun.length).toHtmlEscaped();
        baglam->setText(tr("<b>%1</b> (sayfa %2)<br>%3<span style='color:#c62828;font-weight:bold'>%4</span>%5")
                            .arg(sorun.where == spell::Where::Field ? tr("Form alanı: %1").arg(sorun.name.toHtmlEscaped()) : tr("Yorum: %1").arg(sorun.name.toHtmlEscaped()))
                            .arg(sorun.page + 1)
                            .arg(once, sorun.word().toHtmlEscaped(), sonra));
        baglam->setWordWrap(true);
        baglam->setMinimumWidth(420);
        l->addWidget(baglam);
        auto *duzelt = new QLineEdit(sorun.word());
        auto *oneriler = new QListWidget;
        oneriler->setMaximumHeight(130);
        const QStringList o = denetleyici->suggest(sorun.word());
        oneriler->addItems(o);
        if (o.isEmpty())
            oneriler->addItem(tr("(öneri yok)"));
        else {
            oneriler->setCurrentRow(0);
            duzelt->setText(o.first());
        }
        QObject::connect(oneriler, &QListWidget::currentTextChanged, &d, [duzelt, o](const QString &s) {
            if (o.contains(s))
                duzelt->setText(s);
        });
        l->addWidget(new QLabel(tr("Değiştirilecek:")));
        l->addWidget(duzelt);
        l->addWidget(oneriler);
        auto *dugmeler = new QHBoxLayout;
        enum Sonuc { Degistir = 10, Atla, Sozluk, Dur };
        auto ekle = [&](const QString &yazi, int kod) {
            auto *b = new QPushButton(yazi);
            QObject::connect(b, &QPushButton::clicked, &d, [&d, kod] { d.done(kod); });
            dugmeler->addWidget(b);
        };
        ekle(tr("Değiştir"), Degistir);
        ekle(tr("Atla"), Atla);
        ekle(tr("Hep Atla"), Atla + 100);
        ekle(tr("Sözlüğe Ekle"), Sozluk);
        ekle(tr("Kapat"), Dur);
        l->addLayout(dugmeler);
        const int r = d.exec();
        const QString anahtar = QStringLiteral("%1/%2/%3").arg(sorun.id).arg(sorun.start).arg(sorun.word());
        if (r == Degistir) {
            const QString yeni = duzelt->text();
            if (!yeni.isEmpty() && yeni != sorun.word()) {
                if (!t->run([&] { spell::replaceWord(t->doc(), sorun, yeni); }))
                    return;
                ++degisen;
            } else {
                yoksayilan.insert(anahtar);
            }
        } else if (r == Atla) {
            yoksayilan.insert(anahtar);
            ++atlanan;
        } else if (r == Atla + 100) {
            denetleyici->ignore(sorun.word());
            ++atlanan;
        } else if (r == Sozluk) {
            denetleyici->add(sorun.word());
        } else {
            break;
        }
    }
    showStatus(tr("Yazım denetimi bitti: %1 düzeltme, %2 atlama.").arg(degisen).arg(atlanan), 6000);
}

// ================================================================ tarama

namespace {
// Tarama iyileştirme seçenekleri formu; iptalde false
bool iyilestirmeSor(QWidget *ebeveyn, scan::EnhanceOptions &o, int &dpi, QVariantMap *ham = nullptr, bool sayfaSor = true)
{
    const QStringList kipler = {QObject::tr("Siyah-beyaz (metin belgeleri, en küçük dosya)"), QObject::tr("Gri tonlama"),
                                QObject::tr("Renkli (yalnız eğrilik ve kenar)")};
    std::vector<Field> f = {{Field::Choice, QStringLiteral("kip"), QObject::tr("Çıktı"), kipler.value(0), kipler},
                            {Field::Check, QStringLiteral("egrilik"), QObject::tr("Eğriliği düzelt"), true},
                            {Field::Check, QStringLiteral("kenar"), QObject::tr("Tarayıcı kenarlarını temizle"), true},
                            {Field::Check, QStringLiteral("zemin"), QObject::tr("Gölge ve aydınlatma farkını gider"), true},
                            {Field::Check, QStringLiteral("leke"), QObject::tr("Küçük lekeleri sil"), true},
                            {Field::Integer, QStringLiteral("dpi"), QObject::tr("İşlem çözünürlüğü (DPI)"), dpi, {}, {}, 100, 600}};
    if (sayfaSor)
        f.push_back(sayfaAlani());
    const QVariantMap v = askForm(ebeveyn, QObject::tr("Taramayı İyileştir"), f,
                                  QObject::tr("Sayfalar yeniden resim olarak oluşturulur (sayfadaki metin ve vektörler resme dönüşür). "
                                              "OCR doğruluğunu artırır. Geri alınabilir."), 520);
    if (v.isEmpty())
        return false;
    const int k = kipler.indexOf(v[QStringLiteral("kip")].toString());
    o.mode = k == 1 ? scan::EnhanceOptions::Mode::Gray : k == 2 ? scan::EnhanceOptions::Mode::Keep : scan::EnhanceOptions::Mode::BlackWhite;
    o.deskew = v[QStringLiteral("egrilik")].toBool();
    o.removeBorders = v[QStringLiteral("kenar")].toBool();
    o.flattenBackground = v[QStringLiteral("zemin")].toBool();
    o.despeckle = v[QStringLiteral("leke")].toBool();
    dpi = v[QStringLiteral("dpi")].toInt();
    if (ham)
        *ham = v;
    return true;
}
} // namespace

void MainWindow::enhanceScans()
{
    DocumentTab *t = tab();
    if (!t)
        return;
    scan::EnhanceOptions o;
    int dpi = 300;
    QVariantMap v;
    if (!iyilestirmeSor(this, o, dpi, &v))
        return;
    const QList<int> sayfalar = askPages(v);
    if (runWithProgress(tr("Sayfalar iyileştiriliyor…"), [&](auto &p) { scan::enhancePages(t->doc(), sayfalar, dpi, o, p); })) {
        t->refresh();
        showStatus(tr("%1 sayfa iyileştirildi. Şimdi OCR çalıştırabilirsiniz.").arg(sayfalar.size()), 7000);
    } else {
        t->refresh();
    }
}

void MainWindow::scanFromScanner()
{
    if (!scanner::available()) {
        warn(this, tr("Tarama yalnızca Windows'ta desteklenir ve Windows tarama bileşeni (WIA) gerektirir."));
        return;
    }
    QList<QImage> resimler;
    for (;;) {
        QString hata;
        const QImage im = scanner::acquirePage(&hata, reinterpret_cast<void *>(winId()));
        if (im.isNull()) {
            if (!hata.isEmpty())
                warn(this, hata);
            break;
        }
        resimler.append(im);
        showStatus(tr("%1 sayfa tarandı.").arg(resimler.size()), 4000);
        if (!confirm(this, tr("%1 sayfa tarandı. Başka bir sayfa taransın mı?\n\n(Evet: sıradaki sayfayı yerleştirin ve taramaya devam edin. Hayır: PDF'yi oluştur.)")
                               .arg(resimler.size())))
            break;
    }
    if (resimler.isEmpty())
        return;
    const bool ocrVar = convert::ocrAvailable() && !tessdataDir().isEmpty();
    scan::EnhanceOptions o;
    int dpi = 300;
    const QVariantMap v = askForm(this, tr("Taranan Sayfalar"),
                                  {{Field::Check, QStringLiteral("iyilestir"), tr("Taramayı iyileştir (eğrilik, kenar, leke, gölge)"), true},
                                   {Field::Choice, QStringLiteral("kip"), tr("İyileştirme çıktısı"), tr("Gri tonlama"),
                                    {tr("Siyah-beyaz"), tr("Gri tonlama"), tr("Renkli")}},
                                   {Field::Check, QStringLiteral("ocr"), ocrVar ? tr("OCR ile aranabilir yap (Türkçe + İngilizce)")
                                                                                  : tr("OCR ile aranabilir yap (bu derlemede/kurulumda kullanılamıyor)"),
                                    ocrVar}},
                                  tr("%1 sayfa PDF'ye dönüştürülecek.").arg(resimler.size()), 480);
    if (v.isEmpty())
        return;
    const int kip = QStringList{tr("Siyah-beyaz"), tr("Gri tonlama"), tr("Renkli")}.indexOf(v[QStringLiteral("kip")].toString());
    o.mode = kip == 0 ? scan::EnhanceOptions::Mode::BlackWhite : kip == 1 ? scan::EnhanceOptions::Mode::Gray : scan::EnhanceOptions::Mode::Keep;
    QTemporaryDir gecici;
    QStringList dosyalar;
    for (int i = 0; i < resimler.size(); ++i) {
        QImage im = resimler[i];
        if (im.dotsPerMeterX() <= 0) {
            im.setDotsPerMeterX(11811);   // 300 dpi
            im.setDotsPerMeterY(11811);
        }
        dpi = qBound(100, int(std::lround(im.dotsPerMeterX() * 0.0254)), 600);
        const QString y = QDir(gecici.path()).filePath(QStringLiteral("s%1.png").arg(i, 3, 10, QLatin1Char('0')));
        im.save(y, "PNG");
        dosyalar << y;
    }
    auto *t = new DocumentTab;
    t->createNew(1, QSizeF(595.28, 841.89));
    bool ok = t->run([&] {
        for (const QString &y : dosyalar)
            pages::insertFromFile(t->doc(), y, -1);
        pages::remove(t->doc(), {0});
    });
    if (!ok) {
        delete t;
        return;
    }
    t->setProperty("oneri", tr("Tarama %1.pdf").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH.mm"))));
    QList<int> tum;
    for (int i = 0; i < t->doc().pageCount(); ++i)
        tum.append(i);
    if (v[QStringLiteral("iyilestir")].toBool()) {
        runWithProgress(tr("Sayfalar iyileştiriliyor…"), [&](auto &p) { scan::enhancePages(t->doc(), tum, dpi, o, p); });
        t->refresh();
    }
    if (v[QStringLiteral("ocr")].toBool() && ocrVar) {
        runWithProgress(tr("Metin tanınıyor…"), [&](auto &p) { convert::ocrPages(t->doc(), tum, QStringLiteral("tur+eng"), tessdataDir(), dpi, p); });
        t->refresh();
    }
    t->doc().setModified(true);
    addDocumentTab(t);
    showStatus(tr("Tarama PDF'si hazır. Kaydetmeyi unutmayın."), 8000);
}

// ================================================================ toplu işlem

void MainWindow::batchDialog()
{
    QDialog d(this);
    d.setWindowTitle(tr("Toplu İşlem"));
    d.resize(860, 620);
    auto *ana = new QVBoxLayout(&d);
    auto *govde = new QHBoxLayout;
    ana->addLayout(govde, 1);

    // sol: dosyalar
    auto *sol = new QVBoxLayout;
    sol->addWidget(new QLabel(tr("<b>1. Dosyalar</b>")));
    auto *dosyalar = new QListWidget;
    dosyalar->setSelectionMode(QAbstractItemView::ExtendedSelection);
    dosyalar->setAcceptDrops(false);
    sol->addWidget(dosyalar, 1);
    auto *sd = new QHBoxLayout;
    auto *ekleDosya = new QPushButton(tr("Dosya ekle…"));
    auto *ekleKlasor = new QPushButton(tr("Klasör ekle…"));
    auto *cikar = new QPushButton(tr("Çıkar"));
    sd->addWidget(ekleDosya);
    sd->addWidget(ekleKlasor);
    sd->addWidget(cikar);
    sol->addLayout(sd);
    govde->addLayout(sol, 1);

    // sağ: adımlar
    auto *sag = new QVBoxLayout;
    sag->addWidget(new QLabel(tr("<b>2. Adımlar</b> (yukarıdan aşağı sırayla uygulanır)")));
    auto *adimlar = new QListWidget;
    sag->addWidget(adimlar, 1);
    auto *ad = new QHBoxLayout;
    auto *ekleAdim = new QPushButton(tr("Adım ekle"));
    auto *duzenle = new QPushButton(tr("Düzenle…"));
    auto *sil = new QPushButton(tr("Sil"));
    auto *yukari = new QPushButton(QStringLiteral("▲"));
    auto *asagi = new QPushButton(QStringLiteral("▼"));
    yukari->setMaximumWidth(34);
    asagi->setMaximumWidth(34);
    for (auto *b : {ekleAdim, duzenle, sil, yukari, asagi})
        ad->addWidget(b);
    sag->addLayout(ad);
    auto *sablon = new QHBoxLayout;
    auto *kaydetSablon = new QPushButton(tr("Şablonu kaydet…"));
    auto *yukleSablon = new QPushButton(tr("Şablon yükle…"));
    sablon->addWidget(kaydetSablon);
    sablon->addWidget(yukleSablon);
    sag->addLayout(sablon);
    govde->addLayout(sag, 1);

    // alt: çıktı
    ana->addWidget(new QLabel(tr("<b>3. Çıktı</b>")));
    auto *cikis = new QHBoxLayout;
    auto *klasor = new QLineEdit(m_settings.value(QStringLiteral("toplu/klasor")).toString());
    klasor->setPlaceholderText(tr("Boş = her dosyanın kendi klasörü"));
    auto *gozat = new QPushButton(tr("Klasör seç…"));
    auto *ek = new QLineEdit(m_settings.value(QStringLiteral("toplu/ek"), QStringLiteral("_islendi")).toString());
    ek->setMaximumWidth(120);
    cikis->addWidget(klasor, 1);
    cikis->addWidget(gozat);
    cikis->addWidget(new QLabel(tr("Dosya adı eki:")));
    cikis->addWidget(ek);
    ana->addLayout(cikis);
    auto *secenek = new QHBoxLayout;
    auto *ustune = new QCheckBox(tr("Var olan dosyaların üzerine yaz"));
    auto *pdfYaz = new QCheckBox(tr("PDF çıktısı yaz"));
    pdfYaz->setChecked(true);
    auto *parola = new QLineEdit;
    parola->setEchoMode(QLineEdit::Password);
    parola->setPlaceholderText(tr("Parolalı girdiler için parola"));
    secenek->addWidget(ustune);
    secenek->addWidget(pdfYaz);
    secenek->addWidget(parola, 1);
    ana->addLayout(secenek);
    auto *alt = new QHBoxLayout;
    alt->addStretch();
    auto *calistir = new QPushButton(tr("Çalıştır"));
    calistir->setDefault(true);
    auto *kapat = new QPushButton(tr("Kapat"));
    alt->addWidget(calistir);
    alt->addWidget(kapat);
    ana->addLayout(alt);

    QList<batch::Step> adimListesi;
    auto adimYenile = [&](int sec) {
        adimlar->clear();
        for (const auto &s : adimListesi)
            adimlar->addItem(batch::summary(s));
        if (sec >= 0 && sec < adimlar->count())
            adimlar->setCurrentRow(sec);
    };
    auto dosyaEkle = [&](const QString &y) {
        for (int i = 0; i < dosyalar->count(); ++i)
            if (dosyalar->item(i)->data(Qt::UserRole).toString() == y)
                return;
        auto *it = new QListWidgetItem(QFileInfo(y).fileName());
        it->setData(Qt::UserRole, y);
        it->setToolTip(QDir::toNativeSeparators(y));
        dosyalar->addItem(it);
    };
    QObject::connect(ekleDosya, &QPushButton::clicked, &d, [&] {
        for (const QString &y : QFileDialog::getOpenFileNames(&d, tr("PDF dosyaları"), m_settings.value(QStringLiteral("toplu/son")).toString(), tr("PDF (*.pdf)"))) {
            dosyaEkle(y);
            m_settings.setValue(QStringLiteral("toplu/son"), QFileInfo(y).absolutePath());
        }
    });
    QObject::connect(ekleKlasor, &QPushButton::clicked, &d, [&] {
        const QString k = QFileDialog::getExistingDirectory(&d, tr("PDF'leri içeren klasör"), m_settings.value(QStringLiteral("toplu/son")).toString());
        if (k.isEmpty())
            return;
        m_settings.setValue(QStringLiteral("toplu/son"), k);
        const bool alt = confirm(&d, tr("Alt klasörlerdeki PDF'ler de eklensin mi?"));
        QDirIterator it(k, {QStringLiteral("*.pdf"), QStringLiteral("*.PDF")}, QDir::Files, alt ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        while (it.hasNext())
            dosyaEkle(it.next());
    });
    QObject::connect(cikar, &QPushButton::clicked, &d, [&] { qDeleteAll(dosyalar->selectedItems()); });
    QObject::connect(gozat, &QPushButton::clicked, &d, [&] {
        const QString k = QFileDialog::getExistingDirectory(&d, tr("Çıktı klasörü"), klasor->text());
        if (!k.isEmpty())
            klasor->setText(k);
    });
    auto *adimMenu = new QMenu(&d);
    for (const QString &k : batch::kinds())
        adimMenu->addAction(batch::title(k), &d, [&, k] {
            const std::vector<Field> f = adimAlanlari(k);
            batch::Step s;
            s.kind = k;
            if (!f.empty()) {
                const QVariantMap v = askForm(&d, batch::title(k), f);
                if (v.isEmpty())
                    return;
                s.params = adimAyarlari(v);
            }
            adimListesi.append(s);
            adimYenile(adimListesi.size() - 1);
        });
    ekleAdim->setMenu(adimMenu);
    auto duzenleFn = [&] {
        const int r = adimlar->currentRow();
        if (r < 0)
            return;
        std::vector<Field> f = adimAlanlari(adimListesi[r].kind);
        if (f.empty())
            return;
        varsayilanlariUygula(f, adimListesi[r].params);
        const QVariantMap v = askForm(&d, batch::title(adimListesi[r].kind), f);
        if (v.isEmpty())
            return;
        adimListesi[r].params = adimAyarlari(v);
        adimYenile(r);
    };
    QObject::connect(duzenle, &QPushButton::clicked, &d, duzenleFn);
    QObject::connect(adimlar, &QListWidget::itemDoubleClicked, &d, duzenleFn);
    QObject::connect(sil, &QPushButton::clicked, &d, [&] {
        const int r = adimlar->currentRow();
        if (r >= 0) {
            adimListesi.removeAt(r);
            adimYenile(qMin(r, adimListesi.size() - 1));
        }
    });
    QObject::connect(yukari, &QPushButton::clicked, &d, [&] {
        const int r = adimlar->currentRow();
        if (r > 0) {
            adimListesi.swapItemsAt(r, r - 1);
            adimYenile(r - 1);
        }
    });
    QObject::connect(asagi, &QPushButton::clicked, &d, [&] {
        const int r = adimlar->currentRow();
        if (r >= 0 && r + 1 < adimListesi.size()) {
            adimListesi.swapItemsAt(r, r + 1);
            adimYenile(r + 1);
        }
    });
    QObject::connect(kaydetSablon, &QPushButton::clicked, &d, [&] {
        const QString y = QFileDialog::getSaveFileName(&d, tr("Şablonu kaydet"), QDir(settingsDir(QStringLiteral("toplu"))).filePath(tr("sablon.json")), tr("İşlem şablonu (*.json)"));
        if (y.isEmpty())
            return;
        QFile f(y);
        if (!f.open(QIODevice::WriteOnly) || f.write(batch::stepsToJson(adimListesi)) < 0)
            warn(&d, tr("Şablon yazılamadı."));
    });
    QObject::connect(yukleSablon, &QPushButton::clicked, &d, [&] {
        const QString y = QFileDialog::getOpenFileName(&d, tr("Şablon yükle"), settingsDir(QStringLiteral("toplu")), tr("İşlem şablonu (*.json)"));
        if (y.isEmpty())
            return;
        QFile f(y);
        if (!f.open(QIODevice::ReadOnly)) {
            warn(&d, tr("Şablon okunamadı."));
            return;
        }
        try {
            adimListesi = batch::stepsFromJson(f.readAll());
            adimYenile(0);
        } catch (const std::exception &e) {
            warn(&d, QString::fromUtf8(e.what()));
        }
    });
    QObject::connect(kapat, &QPushButton::clicked, &d, &QDialog::reject);
    QObject::connect(calistir, &QPushButton::clicked, &d, [&] {
        if (dosyalar->count() == 0) {
            warn(&d, tr("Önce dosya ekleyin."));
            return;
        }
        if (adimListesi.isEmpty()) {
            warn(&d, tr("Önce en az bir adım ekleyin."));
            return;
        }
        batch::Job job;
        for (int i = 0; i < dosyalar->count(); ++i)
            job.files << dosyalar->item(i)->data(Qt::UserRole).toString();
        job.steps = adimListesi;
        job.outDir = klasor->text().trimmed();
        job.suffix = ek->text();
        job.overwrite = ustune->isChecked();
        job.savePdf = pdfYaz->isChecked();
        job.password = parola->text();
        job.tessdata = tessdataDir();
        if (job.overwrite && job.suffix.isEmpty() && job.outDir.isEmpty() &&
            !confirm(&d, tr("Dosya adı eki boş ve üzerine yazma açık: ÖZGÜN DOSYALARIN ÜZERİNE YAZILACAK. Devam edilsin mi?")))
            return;
        m_settings.setValue(QStringLiteral("toplu/klasor"), job.outDir);
        m_settings.setValue(QStringLiteral("toplu/ek"), job.suffix);
        QList<batch::Result> sonuc;
        QProgressDialog pd(tr("Toplu işlem çalışıyor…"), tr("İptal"), 0, job.files.size(), &d);
        pd.setWindowModality(Qt::WindowModal);
        pd.setMinimumDuration(0);
        sonuc = batch::run(job, [&](int i, int n, const QString &ileti) {
            pd.setMaximum(qMax(1, n));
            pd.setValue(i);
            pd.setLabelText(ileti.isEmpty() ? tr("Tamamlandı") : tr("%1 / %2: %3").arg(i + 1).arg(n).arg(ileti));
            QApplication::processEvents();
            return !pd.wasCanceled();
        });
        pd.close();
        // sonuç tablosu
        int basarili = 0;
        for (const auto &r : sonuc)
            basarili += r.ok;
        QDialog sd(&d);
        sd.setWindowTitle(tr("Toplu İşlem Sonucu"));
        sd.resize(720, 420);
        auto *sv = new QVBoxLayout(&sd);
        sv->addWidget(new QLabel(tr("<b>%1 dosyadan %2 tanesi başarıyla işlendi.</b>").arg(sonuc.size()).arg(basarili)));
        auto *tablo = new QTableWidget(sonuc.size(), 3);
        tablo->setHorizontalHeaderLabels({tr("Dosya"), tr("Durum"), tr("Çıktı / Hata")});
        tablo->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        tablo->setEditTriggers(QAbstractItemView::NoEditTriggers);
        for (int i = 0; i < sonuc.size(); ++i) {
            const auto &r = sonuc[i];
            tablo->setItem(i, 0, new QTableWidgetItem(QFileInfo(r.file).fileName()));
            tablo->setItem(i, 1, new QTableWidgetItem(r.ok ? tr("Tamam") : tr("Hata")));
            QStringList cikti;
            if (!r.output.isEmpty()) cikti << QDir::toNativeSeparators(r.output);
            for (const QString &x : r.extra) cikti << QDir::toNativeSeparators(x);
            tablo->setItem(i, 2, new QTableWidgetItem(r.ok ? cikti.join(QStringLiteral("; ")) : r.error));
        }
        sv->addWidget(tablo, 1);
        auto *tamam = new QPushButton(tr("Tamam"));
        QObject::connect(tamam, &QPushButton::clicked, &sd, &QDialog::accept);
        sv->addWidget(tamam, 0, Qt::AlignRight);
        sd.exec();
    });
    adimYenile(-1);
    d.exec();
}

} // namespace pa::ui
