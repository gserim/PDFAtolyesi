#include "ui/AnnotDialogs.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidgetAction>

#include "ui/Dialogs.h"
#include "ui/Icons.h"

namespace pa::ui {

// ================================================================ ColorButton

namespace {
const QList<QColor> &hazirRenkler()
{
    static const QList<QColor> l = {
        QColor(0x00, 0x00, 0x00), QColor(0x60, 0x60, 0x60), QColor(0xa0, 0xa0, 0xa0), QColor(0xff, 0xff, 0xff),
        QColor(0xe5, 0x39, 0x35), QColor(0xfb, 0x8c, 0x00), QColor(0xff, 0xeb, 0x3b), QColor(0x43, 0xa0, 0x47),
        QColor(0x1e, 0x88, 0xe5), QColor(0x39, 0x49, 0xab), QColor(0x8e, 0x24, 0xaa), QColor(0xd8, 0x1b, 0x60),
        QColor(0xff, 0xf1, 0x76), QColor(0xb9, 0xf6, 0xca), QColor(0x80, 0xd8, 0xff), QColor(0xff, 0x8a, 0x80),
    };
    return l;
}
} // namespace

ColorButton::ColorButton(bool allowNone, QWidget *parent) : QToolButton(parent), m_allowNone(allowNone)
{
    setPopupMode(QToolButton::InstantPopup);
    setAutoRaise(true);
    auto *m = new QMenu(this);
    auto *panel = new QWidget;
    auto *g = new QGridLayout(panel);
    g->setContentsMargins(6, 6, 6, 6);
    g->setSpacing(3);
    int i = 0;
    for (const QColor &c : hazirRenkler()) {
        auto *d = new QToolButton;
        QPixmap pm(18, 18);
        pm.fill(c);
        QPainter p(&pm);
        p.setPen(QColor(0, 0, 0, 90));
        p.drawRect(0, 0, 17, 17);
        p.end();
        d->setIcon(QIcon(pm));
        d->setAutoRaise(true);
        d->setToolTip(c.name());
        connect(d, &QToolButton::clicked, this, [this, c, m] {
            m->close();
            setColor(c);
            emit colorChanged(c);
        });
        g->addWidget(d, i / 4, i % 4);
        ++i;
    }
    auto *wa = new QWidgetAction(m);
    wa->setDefaultWidget(panel);
    m->addAction(wa);
    m->addSeparator();
    m->addAction(tr("Diğer renk…"), this, [this] {
        QColor c = QColorDialog::getColor(m_color.isValid() ? m_color : Qt::red, this, tr("Renk seçin"));
        if (c.isValid()) {
            setColor(c);
            emit colorChanged(c);
        }
    });
    if (allowNone)
        m->addAction(tr("Yok (saydam)"), this, [this] {
            setColor(QColor());
            emit colorChanged(QColor());
        });
    setMenu(m);
    updateIcon();
}

void ColorButton::setColor(const QColor &c)
{
    m_color = c;
    updateIcon();
}

void ColorButton::updateIcon()
{
    QPixmap pm(22, 22);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r(2, 2, 18, 18);
    if (m_color.isValid()) {
        p.setBrush(m_color);
        p.setPen(QColor(0, 0, 0, 110));
        p.drawRoundedRect(r, 3, 3);
    } else {
        p.setBrush(Qt::white);
        p.setPen(QColor(0, 0, 0, 110));
        p.drawRoundedRect(r, 3, 3);
        p.setPen(QPen(QColor(0xe5, 0x39, 0x35), 2));
        p.drawLine(r.bottomLeft() + QPointF(3, -3), r.topRight() + QPointF(-3, 3));
    }
    p.end();
    setIcon(QIcon(pm));
    setToolTip(m_color.isValid() ? m_color.name() : tr("Yok"));
}

// ================================================================ özellikler

bool editAnnotProperties(QWidget *parent, AnnotInfo &info)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QObject::tr("Yorum Özellikleri — %1").arg(annotTypeName(info.subtype, info.intent)));
    dlg.setMinimumWidth(440);
    auto *v = new QVBoxLayout(&dlg);
    auto *form = new QFormLayout;
    v->addLayout(form);
    auto *yazar = new QLineEdit(info.author);
    form->addRow(QObject::tr("Yazar:"), yazar);
    auto *konu = new QLineEdit(info.subject);
    form->addRow(QObject::tr("Konu:"), konu);
    auto *icerik = new QPlainTextEdit(info.contents);
    icerik->setMinimumHeight(110);
    form->addRow(QObject::tr("İçerik:"), icerik);

    auto *renk = new ColorButton(false);
    renk->setColor(info.color.isValid() ? info.color : QColor(Qt::black));
    form->addRow(info.subtype == QLatin1String("FreeText") ? QObject::tr("Metin rengi:") : QObject::tr("Renk:"), renk);
    ColorButton *dolgu = nullptr;
    if (info.hasFill) {
        dolgu = new ColorButton(true);
        dolgu->setColor(info.fill);
        form->addRow(QObject::tr("Dolgu:"), dolgu);
    }
    auto *saydam = new QSpinBox;
    saydam->setRange(5, 100);
    saydam->setSuffix(QStringLiteral(" %"));
    saydam->setValue(qRound(info.opacity * 100));
    form->addRow(QObject::tr("Opaklık:"), saydam);
    QDoubleSpinBox *kalinlik = nullptr;
    if (info.hasWidth) {
        kalinlik = new QDoubleSpinBox;
        kalinlik->setRange(0, 30);
        kalinlik->setSingleStep(0.5);
        kalinlik->setSuffix(QStringLiteral(" pt"));
        kalinlik->setValue(info.width);
        form->addRow(QObject::tr("Çizgi kalınlığı:"), kalinlik);
    }
    QDoubleSpinBox *boyut = nullptr;
    if (info.subtype == QLatin1String("FreeText")) {
        boyut = new QDoubleSpinBox;
        boyut->setRange(4, 144);
        boyut->setSuffix(QStringLiteral(" pt"));
        boyut->setValue(info.fontSize > 0 ? info.fontSize : 12);
        form->addRow(QObject::tr("Yazı boyutu:"), boyut);
    }
    if (info.modified.isValid())
        form->addRow(QObject::tr("Değiştirilme:"),
                     new QLabel(QLocale(QLocale::Turkish).toString(info.modified.toLocalTime(), QLocale::ShortFormat)));
    form->addRow(QObject::tr("Sayfa:"), new QLabel(QString::number(info.page + 1)));
    if (info.hasFile)
        form->addRow(QObject::tr("Ekli dosya:"), new QLabel(info.fileName));

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    icerik->setFocus();
    if (dlg.exec() != QDialog::Accepted)
        return false;
    info.author = yazar->text();
    info.subject = konu->text();
    info.contents = icerik->toPlainText();
    info.color = renk->color();
    if (dolgu)
        info.fill = dolgu->color();
    info.opacity = saydam->value() / 100.0;
    if (kalinlik)
        info.width = kalinlik->value();
    if (boyut)
        info.fontSize = boyut->value();
    return true;
}

QString askText(QWidget *parent, const QString &title, const QString &label, const QString &initial, bool multiline,
                bool *ok)
{
    if (multiline)
        return QInputDialog::getMultiLineText(parent, title, label, initial, ok);
    return QInputDialog::getText(parent, title, label, QLineEdit::Normal, initial, ok);
}

// ================================================================ bağlantı

bool askLinkTarget(QWidget *parent, int pageCount, int currentPage, QString &target)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QObject::tr("Bağlantı Ekle"));
    dlg.setMinimumWidth(420);
    auto *v = new QVBoxLayout(&dlg);
    auto *web = new QRadioButton(QObject::tr("Web adresi veya e-posta"));
    auto *adres = new QLineEdit;
    adres->setPlaceholderText(QStringLiteral("https://ornek.com  ·  ad@ornek.com"));
    auto *sayfa = new QRadioButton(QObject::tr("Bu belgedeki bir sayfa"));
    auto *no = new QSpinBox;
    no->setRange(1, qMax(1, pageCount));
    no->setValue(qBound(1, currentPage + 1, qMax(1, pageCount)));
    v->addWidget(web);
    v->addWidget(adres);
    v->addSpacing(6);
    auto *h = new QHBoxLayout;
    h->addWidget(sayfa);
    h->addWidget(no);
    h->addStretch();
    v->addLayout(h);
    web->setChecked(true);
    QObject::connect(adres, &QLineEdit::textEdited, web, [web] { web->setChecked(true); });
    QObject::connect(no, &QSpinBox::valueChanged, sayfa, [sayfa] { sayfa->setChecked(true); });
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    adres->setFocus();
    if (dlg.exec() != QDialog::Accepted)
        return false;
    if (sayfa->isChecked()) {
        target = QStringLiteral("#page=%1").arg(no->value());
        return true;
    }
    QString a = adres->text().trimmed();
    if (a.isEmpty())
        return false;
    if (a.contains(QLatin1Char('@')) && !a.contains(QLatin1String("://")) && !a.startsWith(QLatin1String("mailto:")))
        a.prepend(QStringLiteral("mailto:"));
    else if (!a.contains(QLatin1String("://")) && !a.startsWith(QLatin1String("mailto:")))
        a.prepend(QStringLiteral("https://"));
    target = a;
    return true;
}

// ================================================================ ölçek

bool askScale(QWidget *parent, MeasureScale &s)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QObject::tr("Ölçüm Ölçeği"));
    auto *v = new QVBoxLayout(&dlg);
    auto *aciklama = new QLabel(QObject::tr("Belgedeki uzunlukların gerçekte neye karşılık geldiğini girin. "
                                            "Örnek: 1:100 ölçekli bir planda 1 cm = 1 m."));
    aciklama->setWordWrap(true);
    v->addWidget(aciklama);
    const QStringList birimler = {QStringLiteral("mm"), QStringLiteral("cm"), QStringLiteral("m"), QStringLiteral("km"),
                                  QStringLiteral("in"), QStringLiteral("ft"), QStringLiteral("yd"), QStringLiteral("pt")};
    auto *h = new QHBoxLayout;
    auto *kagit = new QDoubleSpinBox;
    kagit->setRange(0.0001, 1e6);
    kagit->setDecimals(4);
    kagit->setValue(s.paper);
    auto *kb = new QComboBox;
    kb->addItems(birimler);
    kb->setCurrentText(s.paperUnit);
    auto *gercek = new QDoubleSpinBox;
    gercek->setRange(0.0001, 1e9);
    gercek->setDecimals(4);
    gercek->setValue(s.real);
    auto *gb = new QComboBox;
    gb->addItems(birimler);
    gb->setCurrentText(s.realUnit);
    h->addWidget(new QLabel(QObject::tr("Belgede")));
    h->addWidget(kagit);
    h->addWidget(kb);
    h->addWidget(new QLabel(QStringLiteral("=")));
    h->addWidget(new QLabel(QObject::tr("Gerçekte")));
    h->addWidget(gercek);
    h->addWidget(gb);
    v->addLayout(h);
    auto *f = new QFormLayout;
    auto *ondalik = new QSpinBox;
    ondalik->setRange(0, 6);
    ondalik->setValue(s.decimals);
    f->addRow(QObject::tr("Ondalık basamak:"), ondalik);
    v->addLayout(f);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Reset);
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(bb->button(QDialogButtonBox::Reset), &QPushButton::clicked, &dlg, [=] {
        kagit->setValue(1);
        kb->setCurrentText(QStringLiteral("cm"));
        gercek->setValue(1);
        gb->setCurrentText(QStringLiteral("cm"));
    });
    v->addWidget(bb);
    if (dlg.exec() != QDialog::Accepted)
        return false;
    s.paper = kagit->value();
    s.paperUnit = kb->currentText();
    s.real = gercek->value();
    s.realUnit = gb->currentText();
    s.decimals = ondalik->value();
    return true;
}

// ================================================================ imza

namespace {
class ImzaTuvali : public QWidget {
public:
    QColor kalem = QColor(0x10, 0x20, 0x60);
    double kalinlik = 3.0;
    QList<QList<QPointF>> cizgiler;

    ImzaTuvali() { setMinimumSize(520, 200); setCursor(Qt::CrossCursor); }
    void temizle() { cizgiler.clear(); update(); }
    bool bos() const { return cizgiler.isEmpty(); }

    QImage resim() const
    {
        QImage img(size() * 2, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.scale(2, 2);
        ciz(p);
        p.end();
        return img;
    }

protected:
    void ciz(QPainter &p) const
    {
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(kalem, kalinlik, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        for (const auto &c : cizgiler) {
            if (c.size() == 1) {
                p.drawPoint(c.first());
                continue;
            }
            QPainterPath yol(c.first());
            for (int i = 1; i + 1 < c.size(); ++i)
                yol.quadTo(c[i], (c[i] + c[i + 1]) / 2);
            yol.lineTo(c.last());
            p.drawPath(yol);
        }
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), Qt::white);
        p.setPen(QPen(QColor(0, 0, 0, 50), 1, Qt::DashLine));
        p.drawLine(20, height() - 45, width() - 20, height() - 45);
        if (cizgiler.isEmpty()) {
            p.setPen(QColor(0, 0, 0, 90));
            p.drawText(rect(), Qt::AlignCenter, QObject::tr("İmzanızı fareyle veya kalemle buraya çizin"));
        }
        ciz(p);
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        cizgiler.append({e->position()});
        update();
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if ((e->buttons() & Qt::LeftButton) && !cizgiler.isEmpty()) {
            cizgiler.last().append(e->position());
            update();
        }
    }
};

QStringList elYazisiFontlari()
{
    const QStringList adaylar = {QStringLiteral("Segoe Script"), QStringLiteral("Lucida Handwriting"),
                                 QStringLiteral("Brush Script MT"), QStringLiteral("Freestyle Script"),
                                 QStringLiteral("Mistral"), QStringLiteral("Ink Free"), QStringLiteral("Gabriola"),
                                 QStringLiteral("URW Chancery L"), QStringLiteral("Z003")};
    QStringList var;
    const QStringList hepsi = QFontDatabase::families();
    for (const QString &a : adaylar)
        if (hepsi.contains(a))
            var.append(a);
    if (var.isEmpty())
        var.append(QFontDatabase::systemFont(QFontDatabase::GeneralFont).family());
    return var;
}
} // namespace

QImage cleanSignatureImage(const QImage &src, bool whiteToTransparent)
{
    QImage img = src.convertToFormat(QImage::Format_ARGB32);
    if (whiteToTransparent) {
        for (int y = 0; y < img.height(); ++y) {
            QRgb *s = reinterpret_cast<QRgb *>(img.scanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                const int r = qRed(s[x]), g = qGreen(s[x]), b = qBlue(s[x]);
                const int acik = qMin(r, qMin(g, b));
                if (acik > 235)
                    s[x] = qRgba(r, g, b, 0);
                else if (acik > 180)   // kenarları yumuşat
                    s[x] = qRgba(r, g, b, qAlpha(s[x]) * (235 - acik) / 55);
            }
        }
    }
    // boş kenarları kırp
    int x0 = img.width(), y0 = img.height(), x1 = -1, y1 = -1;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *s = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x)
            if (qAlpha(s[x]) > 10) {
                x0 = qMin(x0, x); x1 = qMax(x1, x);
                y0 = qMin(y0, y); y1 = qMax(y1, y);
            }
    }
    if (x1 < 0)
        return {};
    const int pay = 6;
    QRect r(QPoint(qMax(0, x0 - pay), qMax(0, y0 - pay)), QPoint(qMin(img.width() - 1, x1 + pay), qMin(img.height() - 1, y1 + pay)));
    return img.copy(r);
}

QImage askSignature(QWidget *parent)
{
    QDialog dlg(parent);
    dlg.setWindowTitle(QObject::tr("İmza Oluştur"));
    auto *v = new QVBoxLayout(&dlg);
    auto *sekmeler = new QTabWidget;
    v->addWidget(sekmeler);

    // --- çiz ---
    auto *cizS = new QWidget;
    auto *cv = new QVBoxLayout(cizS);
    auto *tuval = new ImzaTuvali;
    cv->addWidget(tuval, 1);
    auto *ch = new QHBoxLayout;
    auto *renk = new ColorButton(false);
    renk->setColor(tuval->kalem);
    QObject::connect(renk, &ColorButton::colorChanged, &dlg, [tuval](const QColor &c) { tuval->kalem = c; tuval->update(); });
    auto *kal = new QDoubleSpinBox;
    kal->setRange(1, 8);
    kal->setValue(3);
    kal->setSuffix(QStringLiteral(" px"));
    QObject::connect(kal, &QDoubleSpinBox::valueChanged, &dlg, [tuval](double d) { tuval->kalinlik = d; tuval->update(); });
    auto *temizle = new QPushButton(QObject::tr("Temizle"));
    QObject::connect(temizle, &QPushButton::clicked, &dlg, [tuval] { tuval->temizle(); });
    ch->addWidget(new QLabel(QObject::tr("Renk:")));
    ch->addWidget(renk);
    ch->addWidget(new QLabel(QObject::tr("Kalınlık:")));
    ch->addWidget(kal);
    ch->addStretch();
    ch->addWidget(temizle);
    cv->addLayout(ch);
    sekmeler->addTab(cizS, icon(QStringLiteral("pen")), QObject::tr("Çiz"));

    // --- yaz ---
    auto *yazS = new QWidget;
    auto *yv = new QVBoxLayout(yazS);
    auto *ad = new QLineEdit;
    ad->setPlaceholderText(QObject::tr("Adınız Soyadınız"));
    auto *font = new QComboBox;
    font->addItems(elYazisiFontlari());
    auto *onizleme = new QLabel;
    onizleme->setMinimumHeight(120);
    onizleme->setAlignment(Qt::AlignCenter);
    onizleme->setStyleSheet(QStringLiteral("background:white; border:1px solid #ccc; color:#102060;"));
    auto yaziResmi = [ad, font]() {
        QFont f(font->currentText());
        f.setPixelSize(110);
        f.setItalic(font->currentText() == QFontDatabase::systemFont(QFontDatabase::GeneralFont).family());
        QFontMetrics fm(f);
        const QString t = ad->text().trimmed();
        QImage img(qMax(10, fm.horizontalAdvance(t) + 60), fm.height() + 40, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.setFont(f);
        p.setPen(QColor(0x10, 0x20, 0x60));
        p.drawText(img.rect(), Qt::AlignCenter, t);
        p.end();
        return img;
    };
    auto guncelle = [=] {
        QImage i = yaziResmi();
        onizleme->setPixmap(QPixmap::fromImage(i).scaled(480, 110, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    };
    QObject::connect(ad, &QLineEdit::textChanged, &dlg, guncelle);
    QObject::connect(font, &QComboBox::currentTextChanged, &dlg, guncelle);
    auto *yf = new QFormLayout;
    yf->addRow(QObject::tr("Ad:"), ad);
    yf->addRow(QObject::tr("Yazı tipi:"), font);
    yv->addLayout(yf);
    yv->addWidget(onizleme, 1);
    sekmeler->addTab(yazS, icon(QStringLiteral("keyboard")), QObject::tr("Yaz"));

    // --- resim ---
    auto *resS = new QWidget;
    auto *rv = new QVBoxLayout(resS);
    auto *sec = new QPushButton(icon(QStringLiteral("folder-open")), QObject::tr("Resim dosyası seç…"));
    auto *saydam = new QCheckBox(QObject::tr("Beyaz arkaplanı saydam yap"));
    saydam->setChecked(true);
    auto *resOn = new QLabel(QObject::tr("Taranmış imzanızın fotoğrafını veya PNG dosyasını seçin."));
    resOn->setMinimumHeight(120);
    resOn->setAlignment(Qt::AlignCenter);
    resOn->setStyleSheet(QStringLiteral("background:white; border:1px solid #ccc;"));
    auto *secilen = new QImage;
    QObject::connect(&dlg, &QObject::destroyed, [secilen] { delete secilen; });
    auto resGuncelle = [=] {
        if (secilen->isNull())
            return;
        QImage i = cleanSignatureImage(*secilen, saydam->isChecked());
        if (!i.isNull())
            resOn->setPixmap(QPixmap::fromImage(i).scaled(480, 110, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    };
    QObject::connect(sec, &QPushButton::clicked, &dlg, [=, &dlg] {
        const QString y = QFileDialog::getOpenFileName(&dlg, QObject::tr("İmza resmi"), QString(),
                                                       QObject::tr("Resimler (*.png *.jpg *.jpeg *.bmp *.gif *.tif *.tiff)"));
        if (y.isEmpty())
            return;
        *secilen = QImage(y);
        if (secilen->isNull())
            warn(&dlg, QObject::tr("Resim açılamadı."));
        resGuncelle();
    });
    QObject::connect(saydam, &QCheckBox::toggled, &dlg, resGuncelle);
    rv->addWidget(sec, 0, Qt::AlignLeft);
    rv->addWidget(saydam);
    rv->addWidget(resOn, 1);
    sekmeler->addTab(resS, icon(QStringLiteral("image")), QObject::tr("Resimden"));

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    dlg.resize(600, 380);
    if (dlg.exec() != QDialog::Accepted)
        return {};
    switch (sekmeler->currentIndex()) {
    case 0:
        return tuval->bos() ? QImage() : cleanSignatureImage(tuval->resim(), false);
    case 1:
        return ad->text().trimmed().isEmpty() ? QImage() : cleanSignatureImage(yaziResmi(), false);
    default:
        return secilen->isNull() ? QImage() : cleanSignatureImage(*secilen, saydam->isChecked());
    }
}

// ================================================================ damgalar

QList<StampDef> standardStamps()
{
    return {
        {QStringLiteral("ONAYLANDI"), QColor(0x2e, 0x7d, 0x32)},  {QStringLiteral("REDDEDİLDİ"), QColor(0xc6, 0x28, 0x28)},
        {QStringLiteral("İNCELENDİ"), QColor(0x28, 0x35, 0x93)},  {QStringLiteral("TASLAK"), QColor(0x15, 0x65, 0xc0)},
        {QStringLiteral("GİZLİ"), QColor(0xc6, 0x28, 0x28)},      {QStringLiteral("ÖNEMLİ"), QColor(0xef, 0x6c, 0x00)},
        {QStringLiteral("ACİL"), QColor(0xd8, 0x1b, 0x60)},       {QStringLiteral("ALINDI"), QColor(0x00, 0x79, 0x6b)},
        {QStringLiteral("ÖDENDİ"), QColor(0x2e, 0x7d, 0x32)},     {QStringLiteral("İPTAL"), QColor(0xc6, 0x28, 0x28)},
        {QStringLiteral("ASLI GİBİDİR"), QColor(0x6a, 0x1b, 0x9a)}, {QStringLiteral("SON HALİ"), QColor(0x45, 0x5a, 0x64)},
        {QStringLiteral("BİLGİ İÇİN"), QColor(0x45, 0x5a, 0x64)}, {QStringLiteral("KOPYA"), QColor(0x6d, 0x4c, 0x41)},
    };
}

QImage makeStampImage(const QString &text, const QColor &color, const QString &subline)
{
    QFont f(QStringLiteral("Arial"));
    f.setBold(true);
    f.setPixelSize(120);
    f.setLetterSpacing(QFont::PercentageSpacing, 104);
    QFontMetrics fm(f);
    const int metinG = fm.horizontalAdvance(text);
    QFont alt(QStringLiteral("Arial"));
    alt.setPixelSize(44);
    alt.setBold(true);
    QFontMetrics afm(alt);
    const int altG = subline.isEmpty() ? 0 : afm.horizontalAdvance(subline);
    const int pay = 56;
    const int w = qMax(metinG, altG) + 2 * pay;
    const int h = fm.height() + (subline.isEmpty() ? 0 : afm.height() + 10) + 2 * 34;
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    QColor zemin = color;
    zemin.setAlpha(22);
    p.setBrush(zemin);
    p.setPen(QPen(color, 12));
    p.drawRoundedRect(QRectF(8, 8, w - 16, h - 16), 28, 28);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(color, 3));
    p.drawRoundedRect(QRectF(24, 24, w - 48, h - 48), 18, 18);
    p.setFont(f);
    p.setPen(color);
    const int ust = 34;
    p.drawText(QRect(0, ust, w, fm.height()), Qt::AlignCenter, text);
    if (!subline.isEmpty()) {
        p.setFont(alt);
        p.drawText(QRect(0, ust + fm.height() + 4, w, afm.height()), Qt::AlignCenter, subline);
    }
    p.end();
    return img;
}

} // namespace pa::ui
