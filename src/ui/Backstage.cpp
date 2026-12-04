#include "ui/Backstage.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "core/Document.h"
#include "ui/Dialogs.h"
#include "ui/Icons.h"

namespace pa::ui {

namespace {

struct MenuOge {
    const char *id;
    const char *ad;
    const char *ikon;
};

const MenuOge MENU[] = {
    {"geri", "←  Geri", nullptr}, {"-", "", nullptr},
    {"ac", "Aç", "folder-open"}, {"-", "", nullptr},
    {"kaydet", "Kaydet", "save"}, {"farkli", "Farklı Kaydet", "copy"},
    {"optimize", "Optimize Olarak Kaydet", "compress-arrows-alt"}, {"-", "", nullptr},
    {"yeni", "Yeni Belge", "file"}, {"-", "", nullptr},
    {"yazdir", "Yazdır", "print"}, {"disa", "Dışa Aktar", "file-export"}, {"paylas", "Paylaş", "share-alt"},
    {"-", "", nullptr}, {"geri_al", "Geri Al", "undo"}, {"-", "", nullptr},
    {"ozellikler", "Belge Özellikleri", "info-circle"}, {"-", "", nullptr},
    {"yeniden_adlandir", "Yeniden Adlandır", "i-cursor"}, {"dosya_tasi", "Dosya Taşı", "folder"},
    {"cop", "Çöp Kutusuna Taşı", "trash-alt"}, {"-", "", nullptr},
    {"kapat", "Kapat", "times"}, {"tumunu_kapat", "Tümünü Kapat", "times-circle"}, {"-", "", nullptr},
    {"tercihler", "Tercihler", "cog"}, {"cikis", "Çıkış", "sign-out-alt"},
};

// İlk sayfanın küçük resmini önbellekten getirir / üretir.
QIcon kucukResim(const QString &yol)
{
    QFileInfo fi(yol);
    if (!fi.exists())
        return {};
    QByteArray anahtar = QCryptographicHash::hash(
        (yol + QString::number(fi.lastModified().toSecsSinceEpoch())).toUtf8(), QCryptographicHash::Md5).toHex();
    QString hedef = QDir(settingsDir(QStringLiteral("kucuk_resimler"))).filePath(QString::fromLatin1(anahtar) + ".png");
    if (!QFileInfo::exists(hedef)) {
        try {
            Document d;
            d.open(yol);
            if (d.needsPassword() || d.pageCount() == 0)
                return {};
            QSizeF s = d.pageSize(0);
            d.render(0, 48.0 / qMax(s.width(), s.height())).save(hedef);
        } catch (const std::exception &) {
            return {};
        }
    }
    return QIcon(hedef);
}

} // namespace

Backstage::Backstage(QWidget *parent) : QWidget(parent)
{
    auto *ana = new QHBoxLayout(this);
    ana->setContentsMargins(0, 0, 0, 0);
    ana->setSpacing(0);
    auto *sol = new QFrame;
    sol->setObjectName(QStringLiteral("arkaSahne"));
    sol->setAttribute(Qt::WA_StyledBackground, true);
    sol->setFixedWidth(232);
    auto *sv = new QVBoxLayout(sol);
    sv->setContentsMargins(0, 10, 0, 10);
    sv->setSpacing(0);
    for (const MenuOge &m : MENU) {
        if (QLatin1String(m.id) == QLatin1String("-")) {
            auto *c = new QFrame;
            c->setFixedHeight(1);
            c->setStyleSheet(QStringLiteral("background:rgba(255,255,255,60)"));
            sv->addWidget(c);
            continue;
        }
        auto *d = new QPushButton(m.ikon ? QStringLiteral("  ") + tr(m.ad) : tr(m.ad));
        if (m.ikon)
            d->setIcon(icon(QString::fromLatin1(m.ikon), Qt::white));
        d->setCursor(Qt::PointingHandCursor);
        const QString id = QString::fromLatin1(m.id);
        connect(d, &QPushButton::clicked, this, [this, id] {
            if (id == QLatin1String("geri"))
                emit back();
            else if (id == QLatin1String("ac"))
                m_stack->setCurrentIndex(0);
            else if (id == QLatin1String("disa"))
                m_stack->setCurrentIndex(1);
            else if (id == QLatin1String("paylas"))
                m_stack->setCurrentIndex(2);
            else {
                emit back();
                emit command(id);
            }
        });
        sv->addWidget(d);
        m_menu.insert(id, d);
    }
    sv->addStretch();
    ana->addWidget(sol);
    m_stack = new QStackedWidget;
    ana->addWidget(m_stack, 1);
    m_stack->addWidget(openPage());
    m_stack->addWidget(listPage(tr("Dışa Aktar"), {
        {tr("Word belgesi (.docx)"), QStringLiteral("file-word"), QStringLiteral("aktar_word")},
        {tr("Excel çalışma kitabı (.xlsx)"), QStringLiteral("file-excel"), QStringLiteral("aktar_excel")},
        {tr("PowerPoint sunusu (.pptx)"), QStringLiteral("file-powerpoint"), QStringLiteral("aktar_ppt")},
        {tr("Resim (PNG, JPG)"), QStringLiteral("file-image"), QStringLiteral("aktar_resim")},
        {tr("Metin (.txt)"), QStringLiteral("align-left"), QStringLiteral("aktar_metin")},
    }));
    m_stack->addWidget(listPage(tr("Paylaş"), {
        {tr("E-posta ile gönder"), QStringLiteral("envelope"), QStringLiteral("eposta")},
        {tr("Klasörde göster"), QStringLiteral("folder-open"), QStringLiteral("klasorde_goster")},
    }));
}

QPushButton *Backstage::bigButton(const QString &text, const QString &iconName, const QString &cmd, const QString &sub)
{
    auto *d = new QPushButton(QStringLiteral("  ") + text + (sub.isEmpty() ? QString() : QStringLiteral("\n  ") + sub));
    d->setIcon(icon(iconName, accentColor()));
    d->setIconSize(QSize(30, 30));
    d->setMinimumHeight(56);
    d->setCursor(Qt::PointingHandCursor);
    d->setStyleSheet(QStringLiteral("text-align:left;padding:6px 12px;font-size:13px"));
    connect(d, &QPushButton::clicked, this, [this, cmd] {
        emit back();
        emit command(cmd);
    });
    return d;
}

static QLabel *baslik(const QString &t)
{
    auto *l = new QLabel(t);
    l->setStyleSheet(QStringLiteral("font-size:30px;font-weight:300;padding:4px 0 10px 0"));
    return l;
}

QWidget *Backstage::openPage()
{
    auto *w = new QWidget;
    auto *h = new QHBoxLayout(w);
    h->setContentsMargins(24, 16, 24, 16);
    auto *sol = new QVBoxLayout;
    sol->addWidget(baslik(tr("Aç")));
    sol->addWidget(bigButton(tr("Bilgisayardan aç…"), QStringLiteral("folder-open"), QStringLiteral("ac_diyalog")));
    sol->addWidget(bigButton(tr("Son oturumu geri yükle"), QStringLiteral("history"), QStringLiteral("oturum")));
    sol->addWidget(bigButton(tr("Dosyadan PDF oluştur…"), QStringLiteral("file-import"), QStringLiteral("olustur")));
    sol->addWidget(bigButton(tr("Başlangıç sayfası"), QStringLiteral("th-large"), QStringLiteral("baslangic")));
    sol->addStretch();
    h->addLayout(sol, 2);
    auto *sag = new QVBoxLayout;
    sag->addWidget(baslik(tr("Son dosyalar")));
    m_filter = new QLineEdit;
    m_filter->setPlaceholderText(tr("Bul…"));
    m_filter->setClearButtonEnabled(true);
    connect(m_filter, &QLineEdit::textChanged, this, &Backstage::fillRecent);
    sag->addWidget(m_filter);
    m_list = new QListWidget;
    m_list->setIconSize(QSize(40, 48));
    m_list->setSpacing(2);
    auto ac = [this](QListWidgetItem *it) {
        emit back();
        emit openFile(it->data(Qt::UserRole).toString());
    };
    connect(m_list, &QListWidget::itemClicked, this, ac);
    connect(m_list, &QListWidget::itemActivated, this, ac);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_list, &QListWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *it = m_list->itemAt(pos);
        if (!it)
            return;
        const QString yol = it->data(Qt::UserRole).toString();
        const bool sabit = pinnedFiles().contains(yol);
        QMenu m(this);
        m.addAction(sabit ? tr("Sabitlemeyi kaldır") : tr("Sabitle"), this, [this, yol, sabit] {
            setPinned(yol, !sabit);
            fillRecent();
        });
        m.addAction(tr("Listeden kaldır"), this, [this, yol] {
            setPinned(yol, false);
            removeRecent(yol);
            fillRecent();
        });
        m.addAction(tr("Klasörde göster"), this, [this, yol] { emit command(QStringLiteral("goster:") + yol); });
        m.exec(m_list->mapToGlobal(pos));
    });
    sag->addWidget(m_list, 1);
    sag->addWidget(new QLabel(tr("<span style='color:gray'>Sağ tık: sabitle / listeden kaldır / klasörde göster</span>")));
    h->addLayout(sag, 5);
    return w;
}

QWidget *Backstage::listPage(const QString &title, const QList<QStringList> &items)
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(24, 16, 24, 16);
    v->addWidget(baslik(title));
    for (const QStringList &i : items)
        v->addWidget(bigButton(i[0], i[1], i[2], i.value(3)));
    v->addStretch();
    return w;
}

void Backstage::fillRecent()
{
    m_list->clear();
    const QString f = m_filter->text();
    QStringList sabit = pinnedFiles(), son = recentFiles(), sirali = sabit;
    for (const QString &y : son)
        if (!sirali.contains(y))
            sirali.append(y);
    QList<QListWidgetItem *> kuyruk;
    for (const QString &y : sirali) {
        if (!f.isEmpty() && !y.contains(f, Qt::CaseInsensitive))
            continue;
        QFileInfo fi(y);
        auto *it = new QListWidgetItem(icon(sabit.contains(y) ? QStringLiteral("thumbtack") : QStringLiteral("file-pdf"),
                                            sabit.contains(y) ? accentColor() : QColor(0x9a, 0xa3, 0xad)),
                                       fi.completeBaseName() + QLatin1Char('\n') + QDir::toNativeSeparators(y));
        it->setData(Qt::UserRole, y);
        it->setSizeHint(QSize(0, 54));
        if (!fi.exists())
            it->setForeground(Qt::gray);
        m_list->addItem(it);
        kuyruk.append(it);
    }
    // küçük resimleri sırayla, arayüzü kilitlemeden yükle
    auto *zaman = new QTimer(m_list);
    connect(zaman, &QTimer::timeout, m_list, [this, zaman, kuyruk]() mutable {
        if (kuyruk.isEmpty() || m_list->count() == 0) {
            zaman->deleteLater();
            return;
        }
        QListWidgetItem *it = kuyruk.takeFirst();
        if (m_list->row(it) >= 0) {
            QIcon ik = kucukResim(it->data(Qt::UserRole).toString());
            if (!ik.isNull())
                it->setIcon(ik);
        }
    });
    connect(m_filter, &QLineEdit::textChanged, zaman, &QObject::deleteLater);
    zaman->start(0);
}

void Backstage::showPage(bool documentOpen)
{
    m_stack->setCurrentIndex(0);
    for (const char *k : {"kaydet", "farkli", "optimize", "yazdir", "disa", "paylas", "geri_al", "ozellikler",
                          "yeniden_adlandir", "dosya_tasi", "cop", "kapat", "tumunu_kapat"})
        if (auto *d = m_menu.value(QString::fromLatin1(k)))
            d->setEnabled(documentOpen);
    fillRecent();
    m_filter->setFocus();
}

} // namespace pa::ui
