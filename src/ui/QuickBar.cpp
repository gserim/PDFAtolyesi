#include "ui/QuickBar.h"

#include <QAction>
#include <QCompleter>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QStringListModel>
#include <QTimer>
#include <QToolButton>

#include "ui/Icons.h"

namespace pa::ui {

QuickBar::QuickBar(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("hizliCubuk"));
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedHeight(34);
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(6, 2, 8, 2);
    m_layout->setSpacing(1);
    auto *logo = new QLabel;
    logo->setPixmap(QPixmap(QStringLiteral(":/app.png")).scaled(20, 20, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    m_layout->addWidget(logo);
    m_layout->addSpacing(6);
    m_layout->addStretch(1);
    m_title = new QLabel(tr("PDF Atölyesi"));
    m_title->setAlignment(Qt::AlignCenter);
    m_layout->addWidget(m_title);
    m_layout->addStretch(1);
    m_search = new QLineEdit;
    m_search->setPlaceholderText(tr("Hızlı Başlatma (Ctrl+.)"));
    m_search->setFixedWidth(250);
    m_search->setClearButtonEnabled(true);
    m_search->addAction(icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    m_model = new QStringListModel(this);
    auto *c = new QCompleter(m_model, this);
    c->setCaseSensitivity(Qt::CaseInsensitive);
    c->setFilterMode(Qt::MatchContains);
    c->setMaxVisibleItems(14);
    connect(c, QOverload<const QString &>::of(&QCompleter::activated), this, &QuickBar::runCommand);
    m_search->setCompleter(c);
    connect(m_search, &QLineEdit::returnPressed, this, [this] { runCommand(m_search->text()); });
    m_layout->addWidget(m_search);
}

void QuickBar::addButton(QAction *a)
{
    auto *d = new QToolButton;
    d->setDefaultAction(a);
    d->setAutoRaise(true);
    d->setIconSize(QSize(18, 18));
    m_layout->insertWidget(m_insertAt++, d);
}

void QuickBar::addSeparator()
{
    auto *c = new QFrame;
    c->setFrameShape(QFrame::VLine);
    c->setStyleSheet(QStringLiteral("color:gray"));
    m_layout->insertWidget(m_insertAt++, c);
}

void QuickBar::setTitle(const QString &t) { m_title->setText(t); }

void QuickBar::setCommands(const QHash<QString, QAction *> &commands)
{
    m_commands = commands;
    QStringList adlar = commands.keys();
    adlar.sort(Qt::CaseInsensitive);
    m_model->setStringList(adlar);
}

void QuickBar::focusSearch()
{
    m_search->setFocus();
    m_search->selectAll();
}

void QuickBar::runCommand(const QString &text)
{
    const QString t = text.trimmed();
    QAction *a = m_commands.value(t);
    if (!a) {
        QList<QAction *> uygun;
        for (auto it = m_commands.begin(); it != m_commands.end(); ++it)
            if (it.key().contains(t, Qt::CaseInsensitive))
                uygun.append(it.value());
        if (uygun.size() == 1)
            a = uygun.first();
    }
    if (a && a->isEnabled())
        QTimer::singleShot(0, this, [this, a] {
            m_search->clear();
            a->trigger();
        });
}

} // namespace pa::ui
