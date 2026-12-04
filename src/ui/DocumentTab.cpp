#include "ui/DocumentTab.h"

#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileInfo>
#include <QInputDialog>
#include <QUrl>
#include <QVBoxLayout>

#include "ui/Dialogs.h"

namespace pa::ui {

DocumentTab::DocumentTab(QWidget *parent) : QWidget(parent), m_doc(std::make_unique<Document>())
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    m_view = new PageView(this);
    v->addWidget(m_view);
    connect(m_view, &PageView::currentPageChanged, this, [this](int n) {
        m_lastPage = n;
        emit pageChanged(n);
    });
    connect(m_view, &PageView::rectSelected, this, &DocumentTab::onRect);
    connect(m_view, &PageView::clicked, this, &DocumentTab::onClick);
}

bool DocumentTab::open(const QString &path)
{
    try {
        m_doc->open(path);
        while (m_doc->needsPassword()) {
            bool ok = false;
            QString p = askPassword(this, QFileInfo(path).fileName(), &ok);
            if (!ok)
                return false;
            if (!m_doc->authenticate(p))
                warn(this, tr("Parola yanlış."));
        }
    } catch (const std::exception &e) {
        warn(this, tr("Dosya açılamadı:\n%1").arg(QString::fromUtf8(e.what())));
        return false;
    }
    m_view->setDocument(m_doc.get());
    return true;
}

void DocumentTab::createNew(int pages, QSizeF size)
{
    m_doc->createNew(pages, size);
    m_view->setDocument(m_doc.get());
}

void DocumentTab::openBuffer(const QByteArray &data, const QString &name, bool asNew)
{
    m_doc->openFromBuffer(data, name);
    if (asNew) {
        m_doc->setPath(QString());
        m_doc->setModified(true);
    }
    m_view->setDocument(m_doc.get());
    setProperty("oneri", QFileInfo(name).fileName());
}

QString DocumentTab::suggestedName() const
{
    if (!m_doc->path().isEmpty())
        return QFileInfo(m_doc->path()).fileName();
    QString o = property("oneri").toString();
    return o.isEmpty() ? tr("Adsız.pdf") : o;
}

QString DocumentTab::title() const
{
    return (m_doc->modified() ? QStringLiteral("● ") : QString()) + suggestedName();
}

bool DocumentTab::run(const std::function<void()> &fn, const QString &okMessage)
{
    bool ok = true;
    try {
        fn();
    } catch (const std::exception &e) {
        ok = false;
        warn(this, tr("İşlem yapılamadı:\n%1").arg(QString::fromUtf8(e.what())));
    }
    refresh();
    if (ok && !okMessage.isEmpty())
        emit status(okMessage, 5000);
    return ok;
}

void DocumentTab::refresh()
{
    m_hits.clear();
    m_searchText.clear();
    m_view->setHighlights({}, -1);
    m_view->documentChanged();
    emit changed();
}

// ---------------------------------------------------------------- arama

void DocumentTab::find(const QString &text, bool backward)
{
    if (text.isEmpty())
        return;
    if (text != m_searchText) {
        m_searchText = text;
        try {
            m_hits = m_doc->searchAll(text);
        } catch (const std::exception &) {
            m_hits.clear();
        }
        m_hitIndex = -1;
        // bulunduğumuz sayfadan başla
        for (int i = 0; i < m_hits.size(); ++i)
            if (m_hits[i].page >= currentPage()) {
                m_hitIndex = backward ? i : i - 1;
                break;
            }
    }
    if (m_hits.isEmpty()) {
        m_view->setHighlights({}, -1);
        emit status(tr("'%1' bulunamadı.").arg(text), 4000);
        return;
    }
    const int n = int(m_hits.size());
    m_hitIndex = ((m_hitIndex + (backward ? -1 : 1)) % n + n) % n;
    QList<QPair<int, QRectF>> liste;
    for (const SearchHit &h : m_hits)
        liste.append({h.page, h.rect});
    m_view->setHighlights(liste, m_hitIndex);
    goTo(m_hits[m_hitIndex].page, m_hits[m_hitIndex].rect.topLeft());
    emit status(tr("Sonuç %1 / %2").arg(m_hitIndex + 1).arg(n), 0);
}

void DocumentTab::clearFind()
{
    m_hits.clear();
    m_searchText.clear();
    m_view->setHighlights({}, -1);
}

// ---------------------------------------------------------------- gezinme

void DocumentTab::goTo(int page, QPointF pos, bool record)
{
    int simdiki = currentPage();
    if (record && page != simdiki) {
        m_back.append(simdiki);
        if (m_back.size() > 50)
            m_back.removeFirst();
        m_forward.clear();
    }
    m_view->goToPage(page, pos);
}

void DocumentTab::historyBack()
{
    if (m_back.isEmpty())
        return;
    m_forward.append(currentPage());
    goTo(m_back.takeLast(), QPointF(-1, -1), false);
}

void DocumentTab::historyForward()
{
    if (m_forward.isEmpty())
        return;
    m_back.append(currentPage());
    goTo(m_forward.takeLast(), QPointF(-1, -1), false);
}

// ---------------------------------------------------------------- araçlar

void DocumentTab::onRect(Tool tool, int page, QRectF rect)
{
    if (tool == Tool::TextSelect) {
        QString metin;
        try {
            metin = m_doc->textInRect(page, rect);
        } catch (const std::exception &) {
        }
        if (m_mode == Mode::BookmarkFromText) {
            bool ok = false;
            QString baslik = QInputDialog::getText(this, tr("Yer imi"), tr("Başlık:"), QLineEdit::Normal,
                                                   metin.simplified().left(120), &ok);
            if (ok && !baslik.trimmed().isEmpty()) {
                auto ol = m_doc->outline();
                ol.push_back({1, baslik.trimmed(), page});
                run([&] { m_doc->setOutline(ol); }, tr("Yer imi eklendi."));
            }
            return;
        }
        if (!metin.isEmpty()) {
            QApplication::clipboard()->setText(metin);
            emit status(tr("%1 karakter panoya kopyalandı.").arg(metin.size()), 4000);
        }
    } else if (tool == Tool::Snapshot) {
        try {
            QImage img = m_doc->render(page, 200.0 / 72.0, m_view->showAnnotations(), false, rect);
            QApplication::clipboard()->setImage(img);
            emit status(tr("Anlık görüntü panoya kopyalandı (%1×%2 piksel).").arg(img.width()).arg(img.height()), 4000);
        } catch (const std::exception &e) {
            warn(this, QString::fromUtf8(e.what()));
        }
    }
}

void DocumentTab::onClick(int page, QPointF pos, Qt::KeyboardModifiers)
{
    if (m_view->tool() != Tool::Hand)
        return;
    LinkInfo l;
    try {
        if (!m_doc->linkAt(page, pos, l))
            return;
    } catch (const std::exception &) {
        return;
    }
    if (!l.uri.isEmpty()) {
        if (confirm(this, tr("Bu bağlantı açılsın mı?\n%1").arg(l.uri)))
            QDesktopServices::openUrl(QUrl(l.uri));
    } else if (l.page >= 0) {
        goTo(l.page);
    }
}

} // namespace pa::ui
