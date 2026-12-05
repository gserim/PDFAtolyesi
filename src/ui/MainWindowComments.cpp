// Ana pencere: yorum araçları, biçim grubu, damga/imza ve yorum yönetimi komutları.
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMap>
#include <QMenu>
#include <QMimeData>
#include <QRegularExpression>
#include <QPainter>
#include <QAbstractSpinBox>
#include <QPdfWriter>
#include <QSaveFile>
#include <QSpinBox>
#include <QTabWidget>
#include <QTextDocument>
#include <QUrl>

#include "ui/AnnotDialogs.h"
#include "ui/Dialogs.h"
#include "ui/DocumentTab.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/Panels.h"
#include "ui/SidePanels.h"
#include "ui/Ribbon.h"

namespace pa::ui {

using K = QKeySequence;

namespace {

AnnotStyle varsayilanBicim(AnnotTool t)
{
    AnnotStyle s;
    const QColor kirmizi(0xe5, 0x39, 0x35), sari(0xff, 0xeb, 0x3b), mavi(0x1e, 0x88, 0xe5), yesil(0x43, 0xa0, 0x47);
    s.color = kirmizi;
    s.width = 1.5;
    switch (t) {
    case AnnotTool::Highlight: case AnnotTool::AreaHighlight:
        s.color = sari; break;
    case AnnotTool::FreeHighlight:
        s.color = sari; s.width = 12; s.opacity = 0.45; break;
    case AnnotTool::Underline: s.color = yesil; break;
    case AnnotTool::Squiggly: s.color = QColor(0xd8, 0x1b, 0x60); break;
    case AnnotTool::Caret: s.color = mavi; break;
    case AnnotTool::Note: s.color = QColor(0xff, 0xd5, 0x4f); break;
    case AnnotTool::FileAttach: s.color = mavi; break;
    case AnnotTool::Typewriter: s.color = Qt::black; s.fontSize = 12; break;
    case AnnotTool::TextBox: case AnnotTool::Callout:
        s.color = kirmizi; s.fill = Qt::white; s.width = 1; s.fontSize = 11; break;
    case AnnotTool::Pen: s.color = mavi; s.width = 2; break;
    case AnnotTool::Distance: case AnnotTool::Perimeter: case AnnotTool::Area:
        s.color = QColor(0xd8, 0x1b, 0x60); s.width = 1; break;
    default: break;
    }
    return s;
}

bool dolguDestekli(AnnotTool t)
{
    return t == AnnotTool::TextBox || t == AnnotTool::Callout || t == AnnotTool::Rectangle || t == AnnotTool::Ellipse ||
           t == AnnotTool::Polygon || t == AnnotTool::Cloud || t == AnnotTool::Area;
}

bool kalinlikDestekli(AnnotTool t)
{
    switch (t) {
    case AnnotTool::Note: case AnnotTool::Typewriter: case AnnotTool::Highlight: case AnnotTool::AreaHighlight:
    case AnnotTool::Underline: case AnnotTool::StrikeOut: case AnnotTool::Squiggly: case AnnotTool::Replace:
    case AnnotTool::Caret: case AnnotTool::Stamp: case AnnotTool::Signature: case AnnotTool::Eraser:
    case AnnotTool::FileAttach: case AnnotTool::Link: case AnnotTool::None:
        return false;
    default:
        return true;
    }
}

bool yaziDestekli(AnnotTool t)
{
    return t == AnnotTool::Typewriter || t == AnnotTool::TextBox || t == AnnotTool::Callout;
}

QString aracAdi(AnnotTool t)
{
    switch (t) {
    case AnnotTool::Note: return QObject::tr("Yapışkan Not");
    case AnnotTool::Typewriter: return QObject::tr("Daktilo");
    case AnnotTool::TextBox: return QObject::tr("Metin Kutusu");
    case AnnotTool::Callout: return QObject::tr("Çağrı");
    case AnnotTool::Highlight: return QObject::tr("Vurgu");
    case AnnotTool::AreaHighlight: return QObject::tr("Alan Vurgusu");
    case AnnotTool::FreeHighlight: return QObject::tr("Serbest Vurgu");
    case AnnotTool::Underline: return QObject::tr("Altı Çizili");
    case AnnotTool::StrikeOut: return QObject::tr("Üstü Çizili");
    case AnnotTool::Squiggly: return QObject::tr("Dalgalı");
    case AnnotTool::Replace: return QObject::tr("Metni Değiştir");
    case AnnotTool::Caret: return QObject::tr("Metin Ekle");
    case AnnotTool::Line: return QObject::tr("Çizgi");
    case AnnotTool::Arrow: return QObject::tr("Ok");
    case AnnotTool::Rectangle: return QObject::tr("Dikdörtgen");
    case AnnotTool::Ellipse: return QObject::tr("Elips");
    case AnnotTool::Polygon: return QObject::tr("Çokgen");
    case AnnotTool::Polyline: return QObject::tr("Çoklu Çizgi");
    case AnnotTool::Cloud: return QObject::tr("Bulut");
    case AnnotTool::Stamp: return QObject::tr("Damga");
    case AnnotTool::Signature: return QObject::tr("İmza");
    case AnnotTool::Pen: return QObject::tr("Kalem");
    case AnnotTool::Distance: return QObject::tr("Mesafe");
    case AnnotTool::Perimeter: return QObject::tr("Çevre");
    case AnnotTool::Area: return QObject::tr("Alan");
    default: return QString();
    }
}

QIcon renkNoktasi(const QColor &c)
{
    QPixmap pm(16, 16);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(c);
    p.setPen(Qt::NoPen);
    p.drawEllipse(QRectF(2, 2, 12, 12));
    return QIcon(pm);
}

} // namespace

// ---------------------------------------------------------------- biçimler

QString MainWindow::authorName() const
{
    return m_settings.value(QStringLiteral("yazar"), qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"))).toString();
}

AnnotStyle MainWindow::styleFor(AnnotTool t) const
{
    const int k = int(t);
    if (!m_styles.contains(k)) {
        AnnotStyle st = varsayilanBicim(t);
        const QString g = QStringLiteral("stil/%1/").arg(k);
        if (m_settings.contains(g + QStringLiteral("renk")))
            st.color = QColor(m_settings.value(g + QStringLiteral("renk")).toString());
        if (m_settings.contains(g + QStringLiteral("dolgu")))
            st.fill = QColor(m_settings.value(g + QStringLiteral("dolgu")).toString());
        st.width = m_settings.value(g + QStringLiteral("kalinlik"), st.width).toDouble();
        st.opacity = m_settings.value(g + QStringLiteral("opaklik"), st.opacity).toDouble();
        st.fontSize = m_settings.value(g + QStringLiteral("yazi"), st.fontSize).toDouble();
        m_styles.insert(k, st);
    }
    AnnotStyle st = m_styles.value(k);
    st.author = authorName();
    return st;
}

void MainWindow::setStyleFor(AnnotTool t, const AnnotStyle &st)
{
    const int k = int(t);
    m_styles.insert(k, st);
    const QString g = QStringLiteral("stil/%1/").arg(k);
    m_settings.setValue(g + QStringLiteral("renk"), st.color.isValid() ? st.color.name() : QString());
    m_settings.setValue(g + QStringLiteral("dolgu"), st.fill.isValid() ? st.fill.name() : QString());
    m_settings.setValue(g + QStringLiteral("kalinlik"), st.width);
    m_settings.setValue(g + QStringLiteral("opaklik"), st.opacity);
    m_settings.setValue(g + QStringLiteral("yazi"), st.fontSize);
}

MeasureScale MainWindow::measureScale() const
{
    MeasureScale s;
    s.paper = m_settings.value(QStringLiteral("olcek/kagit"), 1.0).toDouble();
    s.paperUnit = m_settings.value(QStringLiteral("olcek/kagit_birim"), QStringLiteral("cm")).toString();
    s.real = m_settings.value(QStringLiteral("olcek/gercek"), 1.0).toDouble();
    s.realUnit = m_settings.value(QStringLiteral("olcek/gercek_birim"), QStringLiteral("cm")).toString();
    s.decimals = m_settings.value(QStringLiteral("olcek/ondalik"), 2).toInt();
    return s;
}

// Biçim denetimlerini seçili yoruma ya da etkin araca göre doldurur.
void MainWindow::syncFormatWidgets()
{
    if (!m_fmtColor)
        return;
    m_fmtSyncing = true;
    DocumentTab *t = tab();
    AnnotInfo bilgi;
    bool secili = false;
    if (t && t->selectedAnnot()) {
        try {
            secili = annots::find(t->doc(), t->selectedAnnotPage(), t->selectedAnnot(), bilgi);
        } catch (const std::exception &) {
        }
    }
    const AnnotTool arac = AnnotTool(m_annotTool);
    bool etkin = true, dolgu = false, kalinlik = false, yazi = false;
    if (secili) {
        m_fmtTarget->setText(tr("Seçili: %1").arg(annotTypeName(bilgi.subtype, bilgi.intent)));
        m_fmtColor->setColor(bilgi.color);
        m_fmtFill->setColor(bilgi.fill);
        m_fmtWidth->setValue(bilgi.width);
        m_fmtOpacity->setValue(qRound(bilgi.opacity * 100));
        m_fmtFont->setValue(qRound(bilgi.fontSize > 0 ? bilgi.fontSize : 12));
        dolgu = bilgi.hasFill;
        kalinlik = bilgi.hasWidth;
        yazi = bilgi.subtype == QLatin1String("FreeText");
    } else if (arac != AnnotTool::None && !aracAdi(arac).isEmpty()) {
        const AnnotStyle st = styleFor(arac);
        m_fmtTarget->setText(tr("Araç: %1").arg(aracAdi(arac)));
        m_fmtColor->setColor(st.color);
        m_fmtFill->setColor(st.fill);
        m_fmtWidth->setValue(st.width);
        m_fmtOpacity->setValue(qRound(st.opacity * 100));
        m_fmtFont->setValue(qRound(st.fontSize > 0 ? st.fontSize : 12));
        dolgu = dolguDestekli(arac);
        kalinlik = kalinlikDestekli(arac);
        yazi = yaziDestekli(arac);
    } else {
        m_fmtTarget->setText(tr("Bir yorum aracı ya da yorum seçin"));
        etkin = false;
    }
    m_fmtColor->setEnabled(etkin && !(secili && bilgi.subtype == QLatin1String("Stamp")) && arac != AnnotTool::Stamp &&
                           arac != AnnotTool::Signature);
    m_fmtFill->setEnabled(etkin && dolgu);
    m_fmtWidth->setEnabled(etkin && kalinlik);
    m_fmtOpacity->setEnabled(etkin);
    m_fmtFont->setEnabled(etkin && yazi);
    if (m_fmtPanel)
        m_fmtPanel->setToolTip(m_fmtTarget->text());
    m_fmtSyncing = false;
}

void MainWindow::applyFormat()
{
    if (m_fmtSyncing)
        return;
    DocumentTab *t = tab();
    if (t && t->selectedAnnot()) {
        const int sayfa = t->selectedAnnotPage(), id = t->selectedAnnot();
        AnnotInfo bilgi;
        try {
            if (!annots::find(t->doc(), sayfa, id, bilgi))
                return;
        } catch (const std::exception &) {
            return;
        }
        bilgi.color = m_fmtColor->color();
        if (bilgi.hasFill)
            bilgi.fill = m_fmtFill->color();
        bilgi.width = m_fmtWidth->value();
        bilgi.opacity = m_fmtOpacity->value() / 100.0;
        bilgi.fontSize = m_fmtFont->value();
        t->run([&] { annots::setProperties(t->doc(), sayfa, id, bilgi); });
        return;
    }
    const AnnotTool arac = AnnotTool(m_annotTool);
    if (arac == AnnotTool::None)
        return;
    AnnotStyle st = styleFor(arac);
    st.color = m_fmtColor->color();
    st.fill = m_fmtFill->color();
    st.width = m_fmtWidth->value();
    st.opacity = m_fmtOpacity->value() / 100.0;
    st.fontSize = m_fmtFont->value();
    setStyleFor(arac, st);
}

void MainWindow::buildFormatGroup(RibbonPage *p)
{
    RibbonGroup *g = p->addGroup(tr("Biçim"));
    auto *panel = new QWidget;
    auto *grid = new QGridLayout(panel);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(2);
    m_fmtTarget = new QLabel;   // yalnızca araç ipucu için tutulur
    m_fmtTarget->hide();
    m_fmtColor = new ColorButton(false);
    m_fmtFill = new ColorButton(true);
    m_fmtWidth = new QDoubleSpinBox;
    m_fmtWidth->setRange(0, 30);
    m_fmtWidth->setSingleStep(0.5);
    m_fmtWidth->setDecimals(1);
    m_fmtWidth->setSuffix(QStringLiteral(" pt"));
    m_fmtWidth->setToolTip(tr("Çizgi kalınlığı"));
    m_fmtWidth->setKeyboardTracking(false);
    m_fmtOpacity = new QSpinBox;
    m_fmtOpacity->setRange(5, 100);
    m_fmtOpacity->setSingleStep(5);
    m_fmtOpacity->setSuffix(QStringLiteral(" %"));
    m_fmtOpacity->setToolTip(tr("Opaklık"));
    m_fmtOpacity->setKeyboardTracking(false);
    m_fmtFont = new QSpinBox;
    m_fmtFont->setRange(4, 144);
    m_fmtFont->setSuffix(QStringLiteral(" pt"));
    m_fmtFont->setToolTip(tr("Yazı boyutu"));
    m_fmtFont->setKeyboardTracking(false);
    for (QAbstractSpinBox *k : {static_cast<QAbstractSpinBox *>(m_fmtWidth), static_cast<QAbstractSpinBox *>(m_fmtOpacity),
                                static_cast<QAbstractSpinBox *>(m_fmtFont)}) {
        k->setMinimumWidth(78);
        k->setMinimumHeight(24);
    }
    auto etiket = [](const QString &ad, const QString &metin) {
        auto *l = new QLabel(metin);
        l->setToolTip(ad);
        return l;
    };
    grid->addWidget(etiket(tr("Renk"), tr("Renk")), 0, 0);
    grid->addWidget(m_fmtColor, 0, 1);
    grid->addWidget(etiket(tr("Dolgu"), tr("Dolgu")), 0, 2);
    grid->addWidget(m_fmtFill, 0, 3);
    grid->addWidget(etiket(tr("Çizgi kalınlığı"), tr("Kalınlık")), 1, 0);
    grid->addWidget(m_fmtWidth, 1, 1);
    grid->addWidget(etiket(tr("Opaklık"), tr("Opaklık")), 1, 2);
    grid->addWidget(m_fmtOpacity, 1, 3);
    grid->addWidget(etiket(tr("Yazı boyutu"), tr("Yazı")), 2, 0);
    grid->addWidget(m_fmtFont, 2, 1);
    m_fmtPanel = panel;
    g->addWidget(panel);
    connect(m_fmtColor, &ColorButton::colorChanged, this, [this] { applyFormat(); });
    connect(m_fmtFill, &ColorButton::colorChanged, this, [this] { applyFormat(); });
    connect(m_fmtWidth, &QDoubleSpinBox::valueChanged, this, [this] { applyFormat(); });
    connect(m_fmtOpacity, &QSpinBox::valueChanged, this, [this] { applyFormat(); });
    connect(m_fmtFont, &QSpinBox::valueChanged, this, [this] { applyFormat(); });
    syncFormatWidgets();
}

// ---------------------------------------------------------------- araç eylemleri

QAction *MainWindow::annotToolAction(const QString &id, const QString &text, const QString &iconName, AnnotTool tool,
                                     const QString &hint, const QKeySequence &key)
{
    auto *x = new QAction(icon(iconName), text, this);
    x->setCheckable(true);
    if (!key.isEmpty())
        x->setShortcut(key);
    x->setToolTip(QStringLiteral("%1\n%2").arg(text, hint));
    connect(x, &QAction::triggered, this, [this, tool, text, hint] {
        m_annotTool = int(tool);
        if (DocumentTab *t = tab())
            t->setAnnotTool(tool);
        m_hint->setText(QStringLiteral("<b>%1:</b> %2").arg(text, hint));
        syncFormatWidgets();
    });
    m_toolGroup->addAction(x);
    addAction(x);
    m_actions.insert(id, x);
    m_docActions.append(x);
    return x;
}

void MainWindow::buildCommentActions()
{
    auto T = [this] { return tab(); };
    toolAction(QStringLiteral("sec"), tr("Yorumları Seç"), QStringLiteral("mouse-pointer"), Tool::Select,
               tr("Yorumu tıklayıp seçin; sürükleyerek taşıyın, tutamaçlarla boyutlandırın, Delete ile silin, çift tıklayarak düzenleyin"),
               K(Qt::Key_V));
    struct A { const char *id, *ad, *ik; AnnotTool t; const char *ipucu; };
    const QList<A> araclar = {
        {"daktilo", "Daktilo", "keyboard", AnnotTool::Typewriter, "Tıklayın ve yazın; kenarlıksız metin eklenir"},
        {"metin_kutusu", "Metin Kutusu", "font", AnnotTool::TextBox, "Kutuyu çizin (veya tıklayın) ve metni yazın"},
        {"cagri", "Çağrı", "comment-dots", AnnotTool::Callout, "Okun ucundan başlayıp kutunun yerine sürükleyin"},
        {"not", "Yapışkan Not", "sticky-note", AnnotTool::Note, "Notun yerini tıklayın"},
        {"ek_dosya", "Dosya Eki", "paperclip", AnnotTool::FileAttach, "Tıklayın ve eklenecek dosyayı seçin"},
        {"vurgu", "Metin Vurgula", "highlighter", AnnotTool::Highlight, "Vurgulanacak metni sürükleyerek seçin"},
        {"alan_vurgu", "Alanı Vurgula", "square", AnnotTool::AreaHighlight, "Vurgulanacak alanı çizin (taranmış sayfalar için)"},
        {"serbest_vurgu", "Serbest Vurgula", "paint-brush", AnnotTool::FreeHighlight, "Fosforlu kalem gibi serbestçe boyayın"},
        {"altcizgi", "Altı Çizili", "underline", AnnotTool::Underline, "Altı çizilecek metni seçin"},
        {"ustucizili", "Üzeri Çizili", "strikethrough", AnnotTool::StrikeOut, "Üzeri çizilecek metni seçin"},
        {"dalgali", "Dalgalı Çiz", "water", AnnotTool::Squiggly, "Altı dalgalı çizilecek metni seçin"},
        {"metni_degistir", "Metni Değiştir", "text-width", AnnotTool::Replace, "Değiştirilecek metni seçin ve yenisini yazın"},
        {"metin_ekle_isaret", "Metin Ekle", "caret-up", AnnotTool::Caret, "Metnin ekleneceği yeri tıklayın"},
        {"cizgi", "Çizgi", "minus", AnnotTool::Line, "Çizginin başından sonuna sürükleyin"},
        {"ok", "Ok", "long-arrow-alt-right", AnnotTool::Arrow, "Okun başından ucuna sürükleyin"},
        {"kutu", "Dikdörtgen", "vector-square", AnnotTool::Rectangle, "Dikdörtgeni çizin"},
        {"elips", "Elips", "circle", AnnotTool::Ellipse, "Elipsi çizin"},
        {"cokgen", "Çokgen", "draw-polygon", AnnotTool::Polygon, "Köşeleri tıklayın; çift tık veya Enter ile bitirin, Esc iptal"},
        {"coklu", "Çoklu Çizgi", "wave-square", AnnotTool::Polyline, "Noktaları tıklayın; çift tık veya Enter ile bitirin"},
        {"bulut", "Bulut", "cloud", AnnotTool::Cloud, "Bulut biçimli işaretleme alanını çizin"},
        {"damga", "Damga", "stamp", AnnotTool::Stamp, "Damgayı tıklayarak yerleştirin veya alanını çizin; oktan damga seçin"},
        {"imza_gorsel", "İmza Görseli", "file-signature", AnnotTool::Signature, "İmzanızı tıklayarak yerleştirin; ilk seferde imza oluşturulur"},
        {"kalem", "Kalem", "pen", AnnotTool::Pen, "Serbestçe çizin"},
        {"silgi", "Silgi", "eraser", AnnotTool::Eraser, "Silinecek yorumların üzerinden geçin veya tıklayın"},
        {"mesafe", "Mesafe", "ruler", AnnotTool::Distance, "Ölçülecek iki nokta arasında sürükleyin (ölçek: Ölçek…)"},
        {"cevre", "Çevresel Uzunluk", "route", AnnotTool::Perimeter, "Noktaları tıklayın; çift tıkta toplam uzunluk yazılır"},
        {"alan_olcum", "Alan", "ruler-combined", AnnotTool::Area, "Köşeleri tıklayın; çift tıkta alan yazılır"},
        {"baglanti", "Bağlantı Ekle", "link", AnnotTool::Link, "Bağlantı alanını çizin; web adresi veya sayfa seçin"},
    };
    for (const A &x : araclar)
        annotToolAction(QString::fromLatin1(x.id), tr(x.ad), QString::fromLatin1(x.ik), x.t, tr(x.ipucu));

    act(QStringLiteral("olcek"), tr("Ölçek…"), QStringLiteral("sliders-h"), [this] {
        MeasureScale s = measureScale();
        if (!askScale(this, s))
            return;
        m_settings.setValue(QStringLiteral("olcek/kagit"), s.paper);
        m_settings.setValue(QStringLiteral("olcek/kagit_birim"), s.paperUnit);
        m_settings.setValue(QStringLiteral("olcek/gercek"), s.real);
        m_settings.setValue(QStringLiteral("olcek/gercek_birim"), s.realUnit);
        m_settings.setValue(QStringLiteral("olcek/ondalik"), s.decimals);
        showStatus(tr("Ölçek: belgede %1 %2 = gerçekte %3 %4").arg(s.paper).arg(s.paperUnit).arg(s.real).arg(s.realUnit), 5000);
    }, {}, false);
    act(QStringLiteral("yorum_ozet"), tr("Yorumları Özetle"), QStringLiteral("clipboard-list"), [this] { commentSummary(); });
    act(QStringLiteral("yorum_ice"), tr("İçe Aktar"), QStringLiteral("file-import"), [this] { importComments(); });
    act(QStringLiteral("yorum_disa"), tr("Dışa Aktar"), QStringLiteral("file-export"), [this] { exportComments(); });
    act(QStringLiteral("yorum_duz"), tr("Düzleştir"), QStringLiteral("layer-group"), [this] { flattenComments(); });
    act(QStringLiteral("yorum_sil"), tr("Tüm Yorumları Sil"), QStringLiteral("trash-alt"), [this] { deleteAllComments(); });
    act(QStringLiteral("yorum_ekle"), tr("Yorum Ekle"), QStringLiteral("comment-medical"), [this] { a(QStringLiteral("not"))->trigger(); });
    act(QStringLiteral("yorum_onceki"), tr("Önceki"), QStringLiteral("arrow-circle-up"), [T] { T()->stepAnnot(-1); });
    act(QStringLiteral("yorum_sonraki"), tr("Sonraki"), QStringLiteral("arrow-circle-down"), [T] { T()->stepAnnot(1); });
    act(QStringLiteral("yorum_sil_secili"), tr("Seçili Yorumu Sil"), QStringLiteral("times-circle"), [T] { T()->deleteSelectedAnnot(); });
    act(QStringLiteral("yorum_ozellik"), tr("Yorum Özellikleri"), QStringLiteral("sliders-h"), [this, T] {
        if (T()->selectedAnnot())
            T()->editAnnot(T()->selectedAnnotPage(), T()->selectedAnnot());
        else
            showStatus(tr("Önce bir yorum seçin."), 3000);
    });
    act(QStringLiteral("url_baglanti"), tr("URL'lere Bağlantılar Ekle"), QStringLiteral("globe"), [this, T] {
        int n = 0;
        if (T()->run([&] { n = annots::autoLinkUrls(T()->doc()); }))
            showStatus(n ? tr("%1 adres bağlantıya dönüştürüldü.").arg(n) : tr("Bağlantısı olmayan web/e-posta adresi bulunamadı."), 5000);
    });
    act(QStringLiteral("web_kaldir"), tr("Tüm Web Bağlantılarını Kaldır"), QStringLiteral("unlink"), [this, T] {
        if (!confirm(this, tr("Belgedeki tüm web ve e-posta bağlantıları kaldırılsın mı? (Sayfa içi bağlantılar kalır.)")))
            return;
        int n = 0;
        if (T()->run([&] { n = annots::removeWebLinks(T()->doc()); }))
            showStatus(tr("%1 bağlantı kaldırıldı.").arg(n), 5000);
    });
    act(QStringLiteral("yapistir"), tr("Yapıştır"), QStringLiteral("paste"), [this] { pasteFromClipboard(); }, {K::Paste});

    // yorumlar paneli düğmesi
    QAction *panel = m_dockComments->toggleViewAction();
    panel->setIcon(icon(QStringLiteral("comments")));
    panel->setText(tr("Yorumlar"));
    m_actions.insert(QStringLiteral("yorumlar_panel"), panel);
    m_comments->fillToolMenu = [this](QMenu &m) {
        for (const char *k : {"yorum_ozet", "yorum_disa", "yorum_ice", "yorum_duz", "yorum_sil"})
            m.addAction(a(QString::fromLatin1(k)));
    };
}

// ---------------------------------------------------------------- damga ve imza

namespace {
// Büyük harfe çevirir ama <<alan>> adlarına dokunmaz
QString buyukHarf(const QString &metin)
{
    static const QRegularExpression re(QStringLiteral("<<[^>]*>>"));
    QString sonuc;
    int son = 0;
    auto it = re.globalMatch(metin);
    while (it.hasNext()) {
        const auto m = it.next();
        sonuc += metin.mid(son, m.capturedStart() - son).toUpper() + m.captured();
        son = m.capturedEnd();
    }
    return sonuc + metin.mid(son).toUpper();
}

// <<tarih>>, <<saat>>, <<tarihsaat>>, <<kullanici>>, <<dosya>> alanlarını doldurur
QString expandStampTokens(QString metin, const QString &kullanici, const QString &dosya)
{
    const QDateTime simdi = QDateTime::currentDateTime();
    struct Alan { const char *ad; QString deger; };
    const Alan alanlar[] = {{"tarihsaat", simdi.toString(QStringLiteral("dd.MM.yyyy HH:mm"))},
                            {"tarih", simdi.toString(QStringLiteral("dd.MM.yyyy"))},
                            {"saat", simdi.toString(QStringLiteral("HH:mm"))},
                            {"kullanici", kullanici},
                            {"dosya", QFileInfo(dosya).completeBaseName()}};
    for (const Alan &a : alanlar)
        metin.replace(QStringLiteral("<<%1>>").arg(QLatin1String(a.ad)), a.deger, Qt::CaseInsensitive);
    return metin;
}
} // namespace

QMenu *MainWindow::stampMenu()
{
    static QMenu *m = nullptr;
    if (m)
        return m;
    m = new QMenu(this);
    m_stampText = m_settings.value(QStringLiteral("damga/metin"), QStringLiteral("ONAYLANDI")).toString();
    m_stampColor = QColor(m_settings.value(QStringLiteral("damga/renk"), QStringLiteral("#2e7d32")).toString());
    m_stampDated = m_settings.value(QStringLiteral("damga/tarihli"), false).toBool();
    m_stampImage = m_settings.value(QStringLiteral("damga/resim")).toString();
    auto sec = [this](const QString &metin, const QColor &renk, const QString &resim) {
        m_stampText = metin;
        m_stampColor = renk;
        m_stampImage = resim;
        m_settings.setValue(QStringLiteral("damga/metin"), metin);
        m_settings.setValue(QStringLiteral("damga/renk"), renk.name());
        m_settings.setValue(QStringLiteral("damga/resim"), resim);
        QAction *d = a(QStringLiteral("damga"));
        d->setChecked(true);
        d->trigger();
        showStatus(tr("Damga: %1 — sayfada tıklayarak yerleştirin.").arg(resim.isEmpty() ? metin : QFileInfo(resim).fileName()), 5000);
    };
    connect(m, &QMenu::aboutToShow, this, [this, sec] {
        m->clear();
        m->addSection(tr("Standart damgalar"));
        for (const StampDef &d : standardStamps()) {
            QAction *x = m->addAction(renkNoktasi(d.color), d.text, this, [sec, d] { sec(d.text, d.color, QString()); });
            x->setCheckable(true);
            x->setChecked(m_stampImage.isEmpty() && d.text == m_stampText);
        }
        m->addSeparator();
        QAction *tarih = m->addAction(tr("Ad ve tarih ekle"));
        tarih->setCheckable(true);
        tarih->setChecked(m_stampDated);
        connect(tarih, &QAction::toggled, this, [this](bool on) {
            m_stampDated = on;
            m_settings.setValue(QStringLiteral("damga/tarihli"), on);
        });
        m->addAction(icon(QStringLiteral("edit")), tr("Özel Metinli Damga…"), this, [this, sec] {
            QVariantMap v = askForm(this, tr("Özel Damga"), {{Field::Text, QStringLiteral("m"), tr("Metin"), m_stampText, {},
                                                               tr("Dinamik alanlar yerleştirme anında doldurulur: <<tarih>> <<saat>> <<kullanici>> <<dosya>>")},
                                                              {Field::Choice, QStringLiteral("r"), tr("Renk"), tr("Kırmızı"),
                                                               {tr("Kırmızı"), tr("Yeşil"), tr("Mavi"), tr("Turuncu"), tr("Mor"), tr("Gri")}}});
            if (v.isEmpty() || v[QStringLiteral("m")].toString().trimmed().isEmpty())
                return;
            static const QMap<QString, QColor> renkler = {{tr("Kırmızı"), QColor(0xc6, 0x28, 0x28)}, {tr("Yeşil"), QColor(0x2e, 0x7d, 0x32)},
                                                          {tr("Mavi"), QColor(0x15, 0x65, 0xc0)}, {tr("Turuncu"), QColor(0xef, 0x6c, 0x00)},
                                                          {tr("Mor"), QColor(0x6a, 0x1b, 0x9a)}, {tr("Gri"), QColor(0x45, 0x5a, 0x64)}};
            sec(buyukHarf(v[QStringLiteral("m")].toString().trimmed()), renkler.value(v[QStringLiteral("r")].toString()), QString());
        });
        m->addAction(icon(QStringLiteral("image")), tr("Resim Dosyasından Damga…"), this, [this, sec] {
            const QString y = QFileDialog::getOpenFileName(this, tr("Damga resmi"), QString(),
                                                           tr("Resimler (*.png *.jpg *.jpeg *.bmp *.gif *.tif *.tiff)"));
            if (!y.isEmpty())
                sec(m_stampText, m_stampColor, y);
        });
    });
    return m;
}

QMenu *MainWindow::signatureMenu()
{
    static QMenu *m = nullptr;
    if (m)
        return m;
    m = new QMenu(this);
    m->addAction(icon(QStringLiteral("pen")), tr("Yeni İmza Oluştur…"), this, [this] {
        if (!currentSignature(true).isNull())
            a(QStringLiteral("imza_gorsel"))->trigger();
    });
    m->addAction(icon(QStringLiteral("trash-alt")), tr("Kayıtlı İmzayı Sil"), this, [this] {
        QFile::remove(QDir(settingsDir()).filePath(QStringLiteral("imza.png")));
        showStatus(tr("Kayıtlı imza silindi."), 3000);
    });
    return m;
}

QImage MainWindow::currentStamp(QString *name)
{
    stampMenu();   // ayarları yükler
    if (!m_stampImage.isEmpty()) {
        QImage img(m_stampImage);
        if (img.isNull()) {
            warn(this, tr("Damga resmi açılamadı:\n%1").arg(QDir::toNativeSeparators(m_stampImage)));
            return {};
        }
        if (name)
            *name = QFileInfo(m_stampImage).completeBaseName();
        return img;
    }
    const QString metin = expandStampTokens(m_stampText, authorName(), tab() ? tab()->suggestedName() : QString());
    QString alt;
    if (m_stampDated)
        alt = QStringLiteral("%1 • %2").arg(authorName(), QLocale(QLocale::Turkish).toString(QDateTime::currentDateTime(), QStringLiteral("dd.MM.yyyy HH:mm")));
    if (name)
        *name = metin;
    return makeStampImage(metin, m_stampColor.isValid() ? m_stampColor : QColor(0x2e, 0x7d, 0x32), alt);
}

QImage MainWindow::currentSignature(bool forceNew)
{
    const QString yol = QDir(settingsDir()).filePath(QStringLiteral("imza.png"));
    if (!forceNew && QFileInfo::exists(yol)) {
        QImage img(yol);
        if (!img.isNull())
            return img;
    }
    QImage img = askSignature(this);
    if (img.isNull())
        return {};
    img.save(yol, "PNG");
    showStatus(tr("İmza kaydedildi; bir sonraki sefer doğrudan kullanılacak."), 5000);
    return img;
}

// ---------------------------------------------------------------- sekme bağlantıları

void MainWindow::connectCommentTab(DocumentTab *t)
{
    t->styleFor = [this](AnnotTool x) { return styleFor(x); };
    t->measureScale = [this] { return measureScale(); };
    t->currentStamp = [this](QString *ad) { return currentStamp(ad); };
    t->currentSignature = [this] { return currentSignature(); };
    connect(t, &DocumentTab::annotSelectionChanged, this, [this, t](int page, int id) {
        if (t != tab())
            return;
        if (id)
            m_comments->markAnnot(page, id);
        m_props->showAnnot(page, id);
        syncFormatWidgets();
    });
    connect(t, &DocumentTab::escapePressed, this, [this] { a(QStringLiteral("el"))->trigger(); });
}

// ---------------------------------------------------------------- yorum yönetimi

void MainWindow::commentSummary()
{
    DocumentTab *t = tab();
    QList<AnnotInfo> hepsi;
    try {
        hepsi = annots::listAll(t->doc());
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    if (hepsi.isEmpty()) {
        info(this, tr("Bu belgede özetlenecek yorum yok."));
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QLocale tr_(QLocale::Turkish);
    QTextDocument belge;
    QFont yazi(QStringLiteral("Arial"));
    yazi.setPointSizeF(9.5);
    belge.setDefaultFont(yazi);
    QString html = QStringLiteral("<h2 style='color:#1565c0'>%1</h2><p>%2<br>%3 · %4</p>")
                       .arg(tr("Yorum Özeti"), t->suggestedName().toHtmlEscaped(),
                            tr("%1 yorum").arg(hepsi.size()), tr_.toString(QDateTime::currentDateTime(), QLocale::ShortFormat));
    int sonSayfa = -1, n = 0;
    for (const AnnotInfo &a : hepsi) {
        if (a.page != sonSayfa) {
            if (sonSayfa >= 0)
                html += QStringLiteral("</table>");
            html += QStringLiteral("<h3 style='margin-top:14px'>%1</h3>").arg(tr("Sayfa %1").arg(a.page + 1));
            html += QStringLiteral("<table width='100%' cellspacing='0' cellpadding='5' border='1' style='border-collapse:collapse; border-color:#c8ccd2'>");
            sonSayfa = a.page;
        }
        QString resimHtml;
        try {
            const QSizeF ps = t->doc().pageSize(a.page);
            QRectF alan = a.rect.adjusted(-12, -12, 12, 12).intersected(QRectF(QPointF(0, 0), ps));
            if (alan.width() > 2 && alan.height() > 2) {
                const double olcek = qMin(2.0, 240.0 / qMax(alan.width(), alan.height() * 0.6));
                QImage parca = t->doc().render(a.page, olcek, true, false, alan);
                const QUrl url(QStringLiteral("resim://%1").arg(++n));
                belge.addResource(QTextDocument::ImageResource, url, parca);
                const int g = qMin(220, parca.width());
                resimHtml = QStringLiteral("<img src='%1' width='%2'>").arg(url.toString()).arg(g);
            }
        } catch (const std::exception &) {
        }
        QString ust = QStringLiteral("<b>%1</b>").arg(annotTypeName(a.subtype, a.intent).toHtmlEscaped());
        if (!a.author.isEmpty())
            ust += QStringLiteral(" — ") + a.author.toHtmlEscaped();
        if (a.modified.isValid())
            ust += QStringLiteral(" <span style='color:#777'>%1</span>").arg(tr_.toString(a.modified.toLocalTime(), QStringLiteral("dd.MM.yyyy HH:mm")));
        QString icerik = a.contents.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"));
        html += QStringLiteral("<tr><td width='34%' valign='top'>%1</td><td valign='top'>%2<br>%3</td></tr>")
                    .arg(resimHtml, ust, icerik.isEmpty() ? QStringLiteral("<i style='color:#999'>%1</i>").arg(tr("(metin yok)")) : icerik);
    }
    html += QStringLiteral("</table>");
    belge.setHtml(html);
    QByteArray pdf;
    {
        QBuffer buf(&pdf);
        buf.open(QIODevice::WriteOnly);
        QPdfWriter w(&buf);
        w.setPageSize(QPageSize(QPageSize::A4));
        w.setPageMargins(QMarginsF(15, 15, 15, 15), QPageLayout::Millimeter);
        w.setTitle(tr("Yorum Özeti — %1").arg(t->suggestedName()));
        w.setCreator(QStringLiteral("PDF Atölyesi"));
        w.setResolution(300);
        belge.print(&w);
    }
    QApplication::restoreOverrideCursor();
    auto *yeni = new DocumentTab;
    try {
        yeni->openBuffer(pdf, tr("Yorum Özeti.pdf"), true);
    } catch (const std::exception &e) {
        delete yeni;
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    addDocumentTab(yeni);
    showStatus(tr("Yorum özeti oluşturuldu (%1 yorum).").arg(hepsi.size()), 5000);
}

void MainWindow::exportComments()
{
    DocumentTab *t = tab();
    const QString oneri = QFileInfo(t->suggestedName()).completeBaseName() + QStringLiteral(".xfdf");
    const QString yol = QFileDialog::getSaveFileName(this, tr("Yorumları dışa aktar"),
                                                     QDir(QFileInfo(t->doc().path()).absolutePath()).filePath(oneri),
                                                     tr("XFDF yorum dosyası (*.xfdf)"));
    if (yol.isEmpty())
        return;
    try {
        const QByteArray veri = annots::exportXfdf(t->doc(), QFileInfo(t->doc().path()).fileName());
        QSaveFile f(yol);
        if (!f.open(QIODevice::WriteOnly) || f.write(veri) != veri.size() || !f.commit())
            throw MuError("Dosya yazılamadı.");
    } catch (const std::exception &e) {
        warn(this, tr("Dışa aktarılamadı:\n%1").arg(QString::fromUtf8(e.what())));
        return;
    }
    showStatus(tr("Yorumlar dışa aktarıldı: %1").arg(QDir::toNativeSeparators(yol)), 5000);
}

void MainWindow::importComments()
{
    DocumentTab *t = tab();
    const QString yol = QFileDialog::getOpenFileName(this, tr("Yorumları içe aktar"), QFileInfo(t->doc().path()).absolutePath(),
                                                     tr("XFDF yorum dosyası (*.xfdf *.xml)"));
    if (yol.isEmpty())
        return;
    QFile f(yol);
    if (!f.open(QIODevice::ReadOnly)) {
        warn(this, tr("Dosya okunamadı."));
        return;
    }
    const QByteArray veri = f.readAll();
    int n = 0;
    if (t->run([&] { n = annots::importXfdf(t->doc(), veri); }))
        showStatus(tr("%1 yorum içe aktarıldı.").arg(n), 5000);
}

void MainWindow::flattenComments()
{
    DocumentTab *t = tab();
    if (!confirm(this, tr("Tüm yorumlar sayfa içeriğine işlenecek ve artık düzenlenemeyecek.\n"
                          "Bu işlem geri alınabilir (Ctrl+Z). Devam edilsin mi?")))
        return;
    t->run([&] { annots::flatten(t->doc()); }, tr("Yorumlar düzleştirildi."));
}

void MainWindow::deleteAllComments()
{
    DocumentTab *t = tab();
    if (!confirm(this, tr("Belgedeki tüm yorumlar silinsin mi? (Ctrl+Z ile geri alınabilir.)")))
        return;
    int n = 0;
    if (t->run([&] { n = annots::removeAll(t->doc()); }))
        showStatus(tr("%1 yorum silindi.").arg(n), 5000);
}

void MainWindow::pasteFromClipboard()
{
    DocumentTab *t = tab();
    const QMimeData *md = QApplication::clipboard()->mimeData();
    if (!md)
        return;
    const int sayfa = t->currentPage();
    const QSizeF ps = t->doc().pageSize(sayfa);
    if (md->hasImage()) {
        QImage img = qvariant_cast<QImage>(md->imageData());
        if (img.isNull())
            return;
        double w = qMin(ps.width() * 0.6, img.width() * 0.75);
        double h = w * img.height() / qMax(1, img.width());
        if (h > ps.height() * 0.6) {
            h = ps.height() * 0.6;
            w = h * img.width() / qMax(1, img.height());
        }
        const QRectF kutu(QPointF((ps.width() - w) / 2, (ps.height() - h) / 2), QSizeF(w, h));
        int id = 0;
        if (t->run([&] { id = annots::addStamp(t->doc(), sayfa, kutu, img, tr("Yapıştırılan resim"), styleFor(AnnotTool::Stamp)); }))
            t->selectAnnot(sayfa, id);
        return;
    }
    if (md->hasText() && !md->text().trimmed().isEmpty()) {
        const QString metin = md->text().trimmed().left(4000);
        AnnotStyle st = styleFor(AnnotTool::Typewriter);
        const QRectF kutu(QPointF(ps.width() * 0.1, ps.height() * 0.1), QSizeF(ps.width() * 0.8, qMin(ps.height() * 0.8, (metin.count(QLatin1Char('\n')) + 1) * st.fontSize * 1.3 + 10)));
        int id = 0;
        if (t->run([&] { id = annots::addFreeText(t->doc(), sayfa, kutu, metin, st, false); }))
            t->selectAnnot(sayfa, id);
        return;
    }
    showStatus(tr("Panoda yapıştırılabilecek resim veya metin yok."), 3000);
}

} // namespace pa::ui
