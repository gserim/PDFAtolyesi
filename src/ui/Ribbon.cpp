#include "ui/Ribbon.h"

#include <QAction>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace pa::ui {

RibbonGroup::RibbonGroup(const QString &title, QWidget *parent) : QFrame(parent)
{
    setObjectName(QStringLiteral("grup"));
    auto *dis = new QVBoxLayout(this);
    dis->setContentsMargins(4, 2, 6, 1);
    dis->setSpacing(0);
    m_row = new QHBoxLayout;
    m_row->setSpacing(2);
    m_row->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    dis->addLayout(m_row, 1);
    auto *etiket = new QLabel(title);
    etiket->setObjectName(QStringLiteral("grupBaslik"));
    etiket->setAlignment(Qt::AlignCenter);
    dis->addWidget(etiket);
}

QToolButton *RibbonGroup::addLarge(QAction *a, QMenu *menu, bool split)
{
    auto *d = new QToolButton;
    d->setDefaultAction(a);
    d->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    d->setIconSize(QSize(28, 28));
    d->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    QString metin = a->text().remove(QLatin1Char('&'));
    if (metin.size() > 8 && metin.contains(QLatin1Char(' '))) {
        // uzun etiketi en dengeli boşluktan iki satıra böl
        int orta = int(metin.size()) / 2, en = -1;
        for (int i = 0; i < metin.size(); ++i)
            if (metin[i] == QLatin1Char(' ') && (en < 0 || qAbs(i - orta) < qAbs(en - orta)))
                en = i;
        metin = metin.left(en) + QLatin1Char('\n') + metin.mid(en + 1);
        d->setText(metin);
        connect(a, &QAction::changed, d, [d, metin] { if (d->text() != metin) d->setText(metin); });
    }
    if (menu) {
        d->setMenu(menu);
        d->setPopupMode(split ? QToolButton::MenuButtonPopup : QToolButton::InstantPopup);
    }
    int enUzun = 0;
    for (const QString &s : d->text().split(QLatin1Char('\n')))
        enUzun = qMax(enUzun, d->fontMetrics().horizontalAdvance(s));
    d->setMinimumWidth(qMax(58, enUzun + (menu ? 30 : 16)));
    m_row->addWidget(d);
    m_column = nullptr;
    return d;
}

QVBoxLayout *RibbonGroup::column()
{
    if (!m_column || m_columnCount >= 3) {
        auto *sutun = new QWidget;
        m_column = new QVBoxLayout(sutun);
        m_column->setContentsMargins(0, 0, 0, 0);
        m_column->setSpacing(0);
        m_column->setAlignment(Qt::AlignTop);
        m_columnCount = 0;
        m_row->addWidget(sutun);
    }
    ++m_columnCount;
    return m_column;
}

QToolButton *RibbonGroup::addSmall(QAction *a, QMenu *menu)
{
    auto *d = new QToolButton;
    d->setDefaultAction(a);
    d->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    d->setIconSize(QSize(16, 16));
    d->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    if (menu) {
        d->setMenu(menu);
        d->setPopupMode(QToolButton::InstantPopup);
    }
    column()->addWidget(d);
    return d;
}

QWidget *RibbonGroup::addWidget(QWidget *w, const QString &label)
{
    if (label.isEmpty()) {
        column()->addWidget(w);
        return w;
    }
    auto *satir = new QWidget;
    auto *h = new QHBoxLayout(satir);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    auto *l = new QLabel(label);
    l->setMinimumWidth(48);
    h->addWidget(l);
    h->addWidget(w);
    column()->addWidget(satir);
    return satir;
}

QWidget *RibbonGroup::addIconRow(const QList<QAction *> &actions)
{
    auto *satir = new QWidget;
    auto *h = new QHBoxLayout(satir);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    for (QAction *a : actions) {
        auto *d = new QToolButton;
        d->setDefaultAction(a);
        d->setAutoRaise(true);
        d->setIconSize(QSize(16, 16));
        h->addWidget(d);
    }
    h->addStretch();
    column()->addWidget(satir);
    return satir;
}

RibbonPage::RibbonPage(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("seritSayfa"));
    setAttribute(Qt::WA_StyledBackground, true);
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(4, 3, 4, 2);
    m_layout->setSpacing(4);
    m_layout->addStretch(1);
}

RibbonGroup *RibbonPage::addGroup(const QString &title)
{
    auto *g = new RibbonGroup(title);
    m_layout->insertWidget(m_layout->count() - 1, g);
    return g;
}

Ribbon::Ribbon(QWidget *parent) : QTabWidget(parent)
{
    setObjectName(QStringLiteral("serit"));
    setDocumentMode(true);
    setFixedHeight(124);
    tabBar()->setCursor(Qt::PointingHandCursor);
}

RibbonPage *Ribbon::addPage(const QString &title)
{
    auto *p = new RibbonPage;
    addTab(p, title);
    return p;
}

} // namespace pa::ui
