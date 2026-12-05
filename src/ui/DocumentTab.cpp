#include "ui/DocumentTab.h"

#include <QApplication>
#include <QColorDialog>
#include <QTransform>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QInputDialog>
#include <QLineF>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QMenu>
#include <QSaveFile>
#include <QUrl>
#include <QVBoxLayout>
#include <cmath>

#include "core/Editing.h"
#include "core/Forms.h"
#include "core/PageMarks.h"
#include "core/PageObjects.h"
#include "ui/AnnotDialogs.h"
#include "ui/Dialogs.h"
#include "ui/Icons.h"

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
    connect(m_view, &PageView::textSelected, this, &DocumentTab::onTextSelected);
    connect(m_view, &PageView::lineDrawn, this, &DocumentTab::onLine);
    connect(m_view, &PageView::freehandDrawn, this, &DocumentTab::onFreehand);
    connect(m_view, &PageView::polyDrawn, this, &DocumentTab::onPoly);
    connect(m_view, &PageView::contextMenuAt, this, &DocumentTab::onContextMenu);
    connect(m_view, &PageView::annotActivated, this, [this](int page, int id) {
        if (selectionIsField())
            editField(page, id);
        else
            editAnnot(page, id);
    });
    connect(m_view, &PageView::deleteRequested, this, [this] {
        if (selectionIsObject()) {
            objectCommand(QStringLiteral("sil"));
        } else if (selectionIsField()) {
            const int page = m_view->selectedPage(), id = m_view->selectedId();
            m_view->clearSelection();
            run([&] { forms::remove(*m_doc, page, id); }, tr("Alan silindi."));
        } else {
            deleteSelectedAnnot();
        }
    });
    connect(m_view->verticalScrollBar(), &QScrollBar::valueChanged, this, &DocumentTab::commitFieldEditor);
    connect(m_view->horizontalScrollBar(), &QScrollBar::valueChanged, this, &DocumentTab::commitFieldEditor);
    connect(m_view, &PageView::escapePressed, this, &DocumentTab::escapePressed);
    connect(m_view, &PageView::selectionChanged, this, &DocumentTab::annotSelectionChanged);
    connect(m_view, &PageView::annotTransformed, this, [this](int page, int id, QRectF eski, QRectF yeni) {
        if (selectionIsObject()) {
            if (eski.width() < 0.01 || eski.height() < 0.01)
                return;
            QTransform t;
            t.translate(yeni.left(), yeni.top());
            t.scale(yeni.width() / eski.width(), yeni.height() / eski.height());
            t.translate(-eski.left(), -eski.top());
            run([&] { objects::transform(*m_doc, page, {id - 1}, t); });
        } else if (selectionIsField())
            run([&] { forms::setRect(*m_doc, page, id, yeni); });
        else
            run([&] { annots::transform(*m_doc, page, id, eski, yeni); });
    });
    // form alanlarını vurgula
    m_view->overlay = [this](QPainter &p, int page, double zoom) {
        if (!m_showFields || !m_doc->isPdf())
            return;
        if (m_fieldRev != m_doc->revision()) {
            m_fieldRects.clear();
            m_fieldRev = m_doc->revision();
        }
        if (!m_fieldRects.contains(page)) {
            try {
                m_fieldRects.insert(page, forms::widgetRects(*m_doc, page));
            } catch (const std::exception &) {
                m_fieldRects.insert(page, {});
            }
        }
        p.save();
        p.setPen(QPen(QColor(30, 110, 220, 200), 1));
        for (const QRectF &r : m_fieldRects.value(page)) {
            const QRectF v(r.topLeft() * zoom, r.size() * zoom);
            p.fillRect(v, QColor(120, 170, 255, 60));
            p.drawRect(v);
        }
        p.restore();
    };

    // görüntüleyicinin yorum seçimi için kancalar
    m_view->annotAt = [this](int page, QPointF pos) {
        try {
            if (selectionIsObject())
                return objects::hitTest(*m_doc, page, pos, 2.0 / qMax(0.25, m_view->zoom())) + 1;
            if (selectionIsField())
                return forms::hitTest(*m_doc, page, pos);
            return annots::hitTest(*m_doc, page, pos, 3.0 / qMax(0.25, m_view->zoom()));
        } catch (const std::exception &) {
            return 0;
        }
    };
    m_view->annotBounds = [this](int page, int id) {
        AnnotInfo i;
        try {
            if (selectionIsObject())
                return objects::bounds(*m_doc, page, id - 1);
            if (selectionIsField()) {
                forms::FieldInfo f;
                return forms::find(*m_doc, page, id, f) ? f.rect : QRectF();
            }
            if (annots::find(*m_doc, page, id, i))
                return i.rect;
        } catch (const std::exception &) {
        }
        return QRectF();
    };
    m_view->annotResizable = [this](int page, int id) {
        AnnotInfo i;
        try {
            if (selectionIsObject() || selectionIsField())
                return true;
            return annots::find(*m_doc, page, id, i) && i.resizable;
        } catch (const std::exception &) {
            return false;
        }
    };
    m_view->tooltipAt = [this](int page, QPointF pos) -> QString {
        try {
            if (selectionIsObject()) {
                const int k = objects::hitTest(*m_doc, page, pos, 2.0 / qMax(0.25, m_view->zoom()));
                if (k < 0)
                    return {};
                const auto l = objects::list(*m_doc, page);
                return k < l.size() ? objects::kindName(l[k].kind).toHtmlEscaped() : QString();
            }
            if (m_view->tool() == Tool::Hand || selectionIsField()) {
                if (int fid = forms::hitTest(*m_doc, page, pos)) {
                    forms::FieldInfo f;
                    if (forms::find(*m_doc, page, fid, f))
                        return QStringLiteral("<b>%1</b> (%2)%3").arg(f.name.toHtmlEscaped(), forms::typeName(f.type),
                                                                    f.tooltip.isEmpty() ? QString() : QStringLiteral("<br>") + f.tooltip.toHtmlEscaped());
                }
            }
            if (int id = annots::hitTest(*m_doc, page, pos)) {
                AnnotInfo i;
                if (annots::find(*m_doc, page, id, i)) {
                    QString t = QStringLiteral("<b>%1</b>").arg(annotTypeName(i.subtype, i.intent).toHtmlEscaped());
                    if (!i.author.isEmpty())
                        t += QStringLiteral(" — ") + i.author.toHtmlEscaped();
                    if (!i.contents.isEmpty())
                        t += QStringLiteral("<br>") + i.contents.left(400).toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"));
                    return t;
                }
            }
            LinkInfo l;
            if (m_view->tool() == Tool::Hand && m_doc->linkAt(page, pos, l))
                return l.uri.isEmpty() ? tr("Sayfa %1'e git").arg(l.page + 1) : l.uri.toHtmlEscaped();
        } catch (const std::exception &) {
        }
        return {};
    };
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

// ---------------------------------------------------------------- yorum araçları

void DocumentTab::setAnnotTool(AnnotTool t)
{
    m_annotTool = t;
    if (t == AnnotTool::None)
        return;
    m_editTool = EditTool::None;
    Tool hareket = Tool::Rect;
    Preview on = Preview::Box;
    switch (t) {
    case AnnotTool::Note: case AnnotTool::Caret: case AnnotTool::FileAttach:
        hareket = Tool::Click; break;
    case AnnotTool::Typewriter: case AnnotTool::TextBox: case AnnotTool::Stamp: case AnnotTool::Signature:
    case AnnotTool::Rectangle: case AnnotTool::Cloud: case AnnotTool::Link:
        hareket = Tool::Rect; break;
    case AnnotTool::AreaHighlight:
        hareket = Tool::Rect; on = Preview::Highlight; break;
    case AnnotTool::Ellipse:
        hareket = Tool::Rect; on = Preview::Ellipse; break;
    case AnnotTool::Highlight: case AnnotTool::Underline: case AnnotTool::StrikeOut: case AnnotTool::Squiggly:
    case AnnotTool::Replace:
        hareket = Tool::TextSelect; break;
    case AnnotTool::FreeHighlight: case AnnotTool::Pen: case AnnotTool::Eraser:
        hareket = Tool::Freehand; break;
    case AnnotTool::Line: case AnnotTool::Distance: case AnnotTool::Callout:
        hareket = Tool::Line; on = Preview::Line; break;
    case AnnotTool::Arrow:
        hareket = Tool::Line; on = Preview::Arrow; break;
    case AnnotTool::Polygon: case AnnotTool::Polyline: case AnnotTool::Perimeter: case AnnotTool::Area:
        hareket = Tool::Poly; break;
    case AnnotTool::None:
        break;
    }
    m_view->setTool(hareket);
    m_view->setPreview(on);
    m_mode = Mode::Normal;
}

AnnotStyle DocumentTab::style(AnnotTool t) const
{
    return styleFor ? styleFor(t) : AnnotStyle();
}

void DocumentTab::created(int page, int id, const QString &message)
{
    m_lastPage2 = page;
    m_lastId = id;
    if (!message.isEmpty())
        emit status(message, 6000);
}

QRectF DocumentTab::fitOnPage(int page, QRectF r) const
{
    const QSizeF s = m_doc->pageSize(page);
    if (r.right() > s.width()) r.moveRight(s.width() - 4);
    if (r.bottom() > s.height()) r.moveBottom(s.height() - 4);
    if (r.left() < 0) r.moveLeft(4);
    if (r.top() < 0) r.moveTop(4);
    return r;
}

namespace {
// Helvetica'ya yakın ölçülerle metin kutusunun boyutunu tahmin eder (punto).
QSizeF metinBoyutu(const QString &text, double size)
{
    QFont f(QStringLiteral("Helvetica"));
    f.setStyleHint(QFont::SansSerif);
    f.setPixelSize(qMax(1, qRound(size * 10)));
    QFontMetricsF fm(f);
    double w = 0;
    const QStringList satirlar = text.split(QLatin1Char('\n'));
    for (const QString &s : satirlar)
        w = qMax(w, fm.horizontalAdvance(s) / 10.0);
    return QSizeF(w + size * 0.8 + 6, satirlar.size() * size * 1.22 + 6);
}

double cokgenAlani(const QList<QPointF> &p)
{
    double a = 0;
    for (int i = 0; i < p.size(); ++i) {
        const QPointF &x = p[i], &y = p[(i + 1) % p.size()];
        a += x.x() * y.y() - y.x() * x.y();
    }
    return std::abs(a) / 2;
}

double yolUzunlugu(const QList<QPointF> &p, bool kapali)
{
    double l = 0;
    for (int i = 1; i < p.size(); ++i)
        l += QLineF(p[i - 1], p[i]).length();
    if (kapali && p.size() > 2)
        l += QLineF(p.last(), p.first()).length();
    return l;
}

QList<QPointF> sadelestir(const QList<QPointF> &p, double esik)
{
    QList<QPointF> l;
    for (const QPointF &q : p)
        if (l.isEmpty() || QLineF(l.last(), q).length() >= esik)
            l.append(q);
    if (!p.isEmpty() && (l.isEmpty() || l.last() != p.last()))
        l.append(p.last());
    return l;
}
} // namespace

void DocumentTab::typeText(int page, QRectF box, bool border, bool clicked)
{
    bool ok = false;
    const QString metin = askText(this, border ? tr("Metin Kutusu") : tr("Daktilo"), tr("Metin:"), QString(), true, &ok);
    if (!ok || metin.trimmed().isEmpty())
        return;
    AnnotStyle st = style(border ? AnnotTool::TextBox : AnnotTool::Typewriter);
    if (clicked) {
        const QSizeF b = metinBoyutu(metin, st.fontSize > 0 ? st.fontSize : 12);
        box = QRectF(box.topLeft(), border ? QSizeF(qMax(b.width() + 8, 120.0), b.height() + 8) : b);
        box = fitOnPage(page, box);
    }
    int id = 0;
    run([&] { id = annots::addFreeText(*m_doc, page, box, metin, st, border); });
    created(page, id);
}

void DocumentTab::placeImage(int page, QRectF area, bool clicked)
{
    QString ad;
    QImage img;
    if (m_annotTool == AnnotTool::Signature) {
        img = currentSignature ? currentSignature() : QImage();
        ad = tr("İmza");
    } else {
        img = currentStamp ? currentStamp(&ad) : QImage();
    }
    if (img.isNull())
        return;
    const double oran = double(img.height()) / qMax(1, img.width());
    QRectF kutu;
    if (clicked || area.width() < 8) {
        const double w = m_annotTool == AnnotTool::Signature ? 150 : 160;
        kutu = QRectF(area.topLeft() - QPointF(w / 2, w * oran / 2), QSizeF(w, w * oran));
    } else {
        // çizilen alana en-boy oranını koruyarak sığdır
        double w = area.width(), h = w * oran;
        if (h > area.height()) {
            h = area.height();
            w = h / oran;
        }
        kutu = QRectF(area.topLeft(), QSizeF(w, h));
    }
    kutu = fitOnPage(page, kutu);
    AnnotStyle st = style(m_annotTool);
    int id = 0;
    run([&] { id = annots::addStamp(*m_doc, page, kutu, img, ad, st); });
    created(page, id);
}

void DocumentTab::onRect(Tool tool, int page, QRectF rect)
{
    if (m_editTool != EditTool::None) {
        handleEditRect(page, rect, false);
        return;
    }
    if (m_annotTool != AnnotTool::None) {
        const AnnotStyle st = style(m_annotTool);
        int id = 0;
        switch (m_annotTool) {
        case AnnotTool::Typewriter: typeText(page, rect, false, false); break;
        case AnnotTool::TextBox: typeText(page, rect, true, false); break;
        case AnnotTool::Stamp: case AnnotTool::Signature: placeImage(page, rect, false); break;
        case AnnotTool::AreaHighlight:
            run([&] { id = annots::addTextMarkup(*m_doc, page, "Highlight", {rect}, st); });
            created(page, id);
            break;
        case AnnotTool::Rectangle: case AnnotTool::Ellipse: case AnnotTool::Cloud:
            run([&] { id = annots::addShape(*m_doc, page, m_annotTool == AnnotTool::Ellipse, rect, st, m_annotTool == AnnotTool::Cloud); });
            created(page, id);
            break;
        case AnnotTool::Link: {
            QString hedef;
            if (askLinkTarget(this, m_doc->pageCount(), page, hedef))
                run([&] { annots::addLink(*m_doc, page, rect, hedef); }, tr("Bağlantı eklendi."));
            break;
        }
        default:
            break;
        }
        return;
    }
    if (tool == Tool::Snapshot) {
        try {
            QImage img = m_doc->render(page, 200.0 / 72.0, m_view->showAnnotations(), false, rect);
            QApplication::clipboard()->setImage(img);
            emit status(tr("Anlık görüntü panoya kopyalandı (%1×%2 piksel).").arg(img.width()).arg(img.height()), 4000);
        } catch (const std::exception &e) {
            warn(this, QString::fromUtf8(e.what()));
        }
    }
}

void DocumentTab::onTextSelected(int page, QPointF a, QPointF b)
{
    if (m_annotTool == AnnotTool::None) {
        QString metin;
        try {
            metin = m_doc->selectionText(page, a, b);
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
        return;
    }
    QList<QRectF> dortgenler;
    try {
        dortgenler = m_doc->selectionQuads(page, a, b);
    } catch (const std::exception &) {
    }
    if (dortgenler.isEmpty()) {
        emit status(tr("Bu alanda seçilebilir metin yok. Taranmış sayfalarda 'Alanı Vurgula' aracını kullanın."), 6000);
        return;
    }
    const AnnotStyle st = style(m_annotTool);
    int id = 0;
    const char *tur = nullptr;
    switch (m_annotTool) {
    case AnnotTool::Highlight: tur = "Highlight"; break;
    case AnnotTool::Underline: tur = "Underline"; break;
    case AnnotTool::StrikeOut: tur = "StrikeOut"; break;
    case AnnotTool::Squiggly: tur = "Squiggly"; break;
    case AnnotTool::Replace: {
        bool ok = false;
        const QString eski = m_doc->selectionText(page, a, b).simplified();
        const QString yeni = askText(this, tr("Metni Değiştir"), tr("“%1” yerine:").arg(eski.left(60)), QString(), false, &ok);
        if (!ok)
            return;
        run([&] { id = annots::addReplace(*m_doc, page, dortgenler, yeni, st); });
        created(page, id);
        return;
    }
    default:
        return;
    }
    run([&] { id = annots::addTextMarkup(*m_doc, page, tur, dortgenler, st); });
    created(page, id);
}

void DocumentTab::onLine(int page, QPointF a, QPointF b)
{
    const AnnotStyle st = style(m_annotTool);
    int id = 0;
    switch (m_annotTool) {
    case AnnotTool::Line: case AnnotTool::Arrow:
        run([&] { id = annots::addLine(*m_doc, page, a, b, st, m_annotTool == AnnotTool::Arrow); });
        created(page, id);
        break;
    case AnnotTool::Distance: {
        const MeasureScale olcek = measureScale ? measureScale() : MeasureScale();
        const QString deger = olcek.lengthText(QLineF(a, b).length());
        run([&] { id = annots::addLine(*m_doc, page, a, b, st, false, deger, true); });
        created(page, id, tr("Mesafe: %1").arg(deger));
        break;
    }
    case AnnotTool::Callout: {
        bool ok = false;
        const QString metin = askText(this, tr("Çağrı"), tr("Metin:"), QString(), true, &ok);
        if (!ok || metin.trimmed().isEmpty())
            return;
        const QSizeF bs = metinBoyutu(metin, st.fontSize > 0 ? st.fontSize : 12);
        const QSizeF s(qMax(bs.width() + 8, 110.0), bs.height() + 8);
        // kutu, sürüklemenin bittiği yere; ok ucu başlangıç noktasında
        QRectF kutu(b.x() >= a.x() ? b : QPointF(b.x() - s.width(), b.y()), s);
        kutu.moveTop(b.y() - s.height() / 2);
        kutu = fitOnPage(page, kutu);
        run([&] { id = annots::addFreeText(*m_doc, page, kutu, metin, st, true, &a); });
        created(page, id);
        break;
    }
    default:
        break;
    }
}

void DocumentTab::onFreehand(int page, const QList<QPointF> &pts)
{
    if (m_annotTool == AnnotTool::Eraser) {
        QList<int> ids;
        try {
            ids = annots::hitTestPath(*m_doc, page, pts, 2.0);
        } catch (const std::exception &) {
        }
        if (!ids.isEmpty())
            run([&] { annots::removeMany(*m_doc, page, ids); }, tr("%1 yorum silindi.").arg(ids.size()));
        return;
    }
    if (m_annotTool != AnnotTool::Pen && m_annotTool != AnnotTool::FreeHighlight)
        return;
    const AnnotStyle st = style(m_annotTool);
    const QList<QPointF> sade = sadelestir(pts, 0.8 / qMax(0.25, m_view->zoom()));
    int id = 0;
    run([&] { id = annots::addInk(*m_doc, page, {sade}, st); });
    created(page, id);
}

void DocumentTab::onPoly(int page, const QList<QPointF> &pts)
{
    const AnnotStyle st = style(m_annotTool);
    const MeasureScale olcek = measureScale ? measureScale() : MeasureScale();
    int id = 0;
    switch (m_annotTool) {
    case AnnotTool::Polygon: case AnnotTool::Polyline:
        if (m_annotTool == AnnotTool::Polygon && pts.size() < 3) {
            emit status(tr("Çokgen için en az üç nokta gerekli."), 4000);
            return;
        }
        run([&] { id = annots::addPolygon(*m_doc, page, pts, m_annotTool == AnnotTool::Polygon, st); });
        created(page, id);
        break;
    case AnnotTool::Perimeter: case AnnotTool::Area: {
        const bool alan = m_annotTool == AnnotTool::Area;
        if (alan && pts.size() < 3) {
            emit status(tr("Alan ölçümü için en az üç nokta gerekli."), 4000);
            return;
        }
        const QString deger = alan ? olcek.areaText(cokgenAlani(pts)) : olcek.lengthText(yolUzunlugu(pts, false));
        // Ölçüm şekli + sayfada görünen değer etiketi tek geri alma adımı olsun
        run([&] {
            m_doc->edit(alan ? "Alan ölçümü" : "Çevre ölçümü", [&] {
                id = annots::addPolygon(*m_doc, page, pts, alan, st, false, deger,
                                        alan ? QStringLiteral("PolygonDimension") : QStringLiteral("PolyLineDimension"));
                QPointF yer = pts.last();
                if (alan) {
                    yer = QPointF(0, 0);
                    for (const QPointF &q : pts) yer += q;
                    yer /= pts.size();
                }
                AnnotStyle et = st;
                et.fontSize = 10;
                et.opacity = 1;
                const QSizeF b = metinBoyutu(deger, et.fontSize);
                QRectF kutu(yer - QPointF(alan ? b.width() / 2 : -4, b.height() / 2), b);
                annots::addFreeText(*m_doc, page, fitOnPage(page, kutu), deger, et, false);
            });
        });
        created(page, id, (alan ? tr("Alan: %1") : tr("Çevre uzunluğu: %1")).arg(deger));
        break;
    }
    default:
        break;
    }
}

void DocumentTab::onClick(int page, QPointF pos, Qt::KeyboardModifiers)
{
    commitFieldEditor();
    if (m_editTool != EditTool::None) {
        switch (m_editTool) {
        case EditTool::TextEdit: editTextAt(page, pos, false); break;
        case EditTool::ParagraphEdit: editTextAt(page, pos, true); break;
        case EditTool::FieldSelect: break;
        default: handleEditRect(page, QRectF(pos, QSizeF()), true); break;
        }
        return;
    }
    if (m_annotTool != AnnotTool::None) {
        const AnnotStyle st = style(m_annotTool);
        int id = 0;
        bool ok = false;
        switch (m_annotTool) {
        case AnnotTool::Note: {
            const QString metin = askText(this, tr("Yapışkan Not"), tr("Not:"), QString(), true, &ok);
            if (!ok)
                return;
            run([&] { id = annots::addNote(*m_doc, page, pos - QPointF(10, 10), metin, st); });
            created(page, id);
            break;
        }
        case AnnotTool::Caret: {
            const QString metin = askText(this, tr("Metin Ekle"), tr("Eklenecek metin:"), QString(), false, &ok);
            if (!ok)
                return;
            run([&] { id = annots::addCaret(*m_doc, page, pos, metin, st); });
            created(page, id);
            break;
        }
        case AnnotTool::FileAttach: {
            const QString yol = QFileDialog::getOpenFileName(this, tr("Eklenecek dosya"));
            if (yol.isEmpty())
                return;
            run([&] { id = annots::addFileAttachment(*m_doc, page, pos - QPointF(9, 11), yol, st); });
            created(page, id, tr("Dosya eklendi: %1").arg(QFileInfo(yol).fileName()));
            break;
        }
        case AnnotTool::Typewriter: typeText(page, QRectF(pos - QPointF(2, 8), QSizeF()), false, true); break;
        case AnnotTool::TextBox: typeText(page, QRectF(pos, QSizeF()), true, true); break;
        case AnnotTool::Stamp: case AnnotTool::Signature: placeImage(page, QRectF(pos, QSizeF()), true); break;
        case AnnotTool::Eraser: {
            int hedef = 0;
            try {
                hedef = annots::hitTest(*m_doc, page, pos, 3);
            } catch (const std::exception &) {
            }
            if (hedef)
                run([&] { annots::remove(*m_doc, page, hedef); }, tr("Yorum silindi."));
            break;
        }
        default:
            break;
        }
        return;
    }
    if (m_view->tool() != Tool::Hand)
        return;
    if (fillField(page, pos))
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

// ---------------------------------------------------------------- seçili yorum

void DocumentTab::selectAnnot(int page, int id)
{
    AnnotInfo i;
    try {
        if (!annots::find(*m_doc, page, id, i))
            return;
    } catch (const std::exception &) {
        return;
    }
    goTo(page, i.rect.topLeft() - QPointF(30, 60));
    m_view->setSelection(page, id);
    m_view->setFocus();
    emit annotSelectionChanged(page, id);
}

void DocumentTab::editAnnot(int page, int id)
{
    AnnotInfo i;
    try {
        if (!annots::find(*m_doc, page, id, i))
            return;
    } catch (const std::exception &) {
        return;
    }
    if (editAnnotProperties(this, i))
        run([&] { annots::setProperties(*m_doc, page, id, i); });
}

void DocumentTab::deleteSelectedAnnot()
{
    const int page = m_view->selectedPage(), id = m_view->selectedId();
    if (!id)
        return;
    m_view->clearSelection();
    run([&] { annots::remove(*m_doc, page, id); }, tr("Yorum silindi."));
}

void DocumentTab::saveAttachment(int page, int id)
{
    QString ad;
    QByteArray veri;
    try {
        veri = annots::attachmentData(*m_doc, page, id, &ad);
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    const QString yol = QFileDialog::getSaveFileName(this, tr("Eki kaydet"), QDir::home().filePath(ad));
    if (yol.isEmpty())
        return;
    QSaveFile f(yol);
    if (!f.open(QIODevice::WriteOnly) || f.write(veri) != veri.size() || !f.commit()) {
        warn(this, tr("Dosya yazılamadı."));
        return;
    }
    emit status(tr("Ek kaydedildi: %1").arg(QDir::toNativeSeparators(yol)), 5000);
}

void DocumentTab::stepAnnot(int delta)
{
    QList<AnnotInfo> hepsi;
    try {
        hepsi = annots::listAll(*m_doc);
    } catch (const std::exception &) {
        return;
    }
    if (hepsi.isEmpty()) {
        emit status(tr("Bu belgede yorum yok."), 3000);
        return;
    }
    int simdiki = -1;
    for (int i = 0; i < hepsi.size(); ++i)
        if (hepsi[i].page == m_view->selectedPage() && hepsi[i].id == m_view->selectedId())
            simdiki = i;
    int hedef;
    if (simdiki < 0) {
        // seçim yoksa bulunulan sayfadan başla
        const int sayfa = currentPage();
        hedef = delta > 0 ? 0 : int(hepsi.size()) - 1;
        if (delta > 0) {
            for (int i = 0; i < hepsi.size(); ++i)
                if (hepsi[i].page >= sayfa) {
                    hedef = i;
                    break;
                }
        } else {
            for (int i = int(hepsi.size()) - 1; i >= 0; --i)
                if (hepsi[i].page <= sayfa) {
                    hedef = i;
                    break;
                }
        }
    } else {
        hedef = (simdiki + delta + int(hepsi.size())) % int(hepsi.size());
    }
    selectAnnot(hepsi[hedef].page, hepsi[hedef].id);
    emit status(tr("Yorum %1 / %2").arg(hedef + 1).arg(hepsi.size()), 3000);
}

void DocumentTab::onContextMenu(int page, QPointF pos, QPoint global)
{
    if (selectionIsObject()) {
        objectMenu(page, pos, global);
        return;
    }
    QMenu m(this);
    int id = 0;
    AnnotInfo bilgi;
    LinkInfo bag;
    bool bagVar = false;
    try {
        id = annots::hitTest(*m_doc, page, pos);
        if (id)
            annots::find(*m_doc, page, id, bilgi);
        bagVar = m_doc->linkAt(page, pos, bag);
    } catch (const std::exception &) {
    }
    if (id) {
        m.addSection(annotTypeName(bilgi.subtype, bilgi.intent));
        m.addAction(icon(QStringLiteral("sliders-h")), tr("Özellikler…"), this, [=, this] { editAnnot(page, id); });
        if (!bilgi.contents.isEmpty())
            m.addAction(icon(QStringLiteral("copy")), tr("Metni Kopyala"), this,
                        [=] { QApplication::clipboard()->setText(bilgi.contents); });
        if (bilgi.hasFile)
            m.addAction(icon(QStringLiteral("save")), tr("Eki Kaydet…"), this, [=, this] { saveAttachment(page, id); });
        m.addAction(icon(QStringLiteral("trash-alt")), tr("Sil"), this, [=, this] {
            m_view->clearSelection();
            run([&] { annots::remove(*m_doc, page, id); }, tr("Yorum silindi."));
        });
        m.addSeparator();
    }
    if (bagVar) {
        m.addSection(tr("Bağlantı"));
        if (!bag.uri.isEmpty())
            m.addAction(icon(QStringLiteral("copy")), tr("Adresi Kopyala"), this, [=] { QApplication::clipboard()->setText(bag.uri); });
        m.addAction(icon(QStringLiteral("unlink")), tr("Bağlantıyı Sil"), this,
                    [=, this] { run([&] { annots::removeLinkAt(*m_doc, page, pos); }, tr("Bağlantı silindi.")); });
        m.addSeparator();
    }
    m.addAction(icon(QStringLiteral("sticky-note")), tr("Buraya Not Ekle"), this, [=, this] {
        bool ok = false;
        const QString metin = askText(this, tr("Yapışkan Not"), tr("Not:"), QString(), true, &ok);
        if (!ok)
            return;
        int yeni = 0;
        run([&] { yeni = annots::addNote(*m_doc, page, pos - QPointF(10, 10), metin, style(AnnotTool::Note)); });
        created(page, yeni);
    });
    m.addAction(icon(QStringLiteral("keyboard")), tr("Buraya Yaz (Daktilo)"), this,
                [=, this] { typeText(page, QRectF(pos - QPointF(2, 8), QSizeF()), false, true); });
    m.addAction(icon(QStringLiteral("copy")), tr("Sayfa Metnini Kopyala"), this, [=, this] {
        QApplication::clipboard()->setText(m_doc->pageText(page));
        emit status(tr("Sayfa metni kopyalandı."), 3000);
    });
    m.exec(global);
}

// ---------------------------------------------------------------- düzenleme ve formlar

void DocumentTab::setEditTool(EditTool t)
{
    commitFieldEditor();
    m_editTool = t;
    if (t == EditTool::None)
        return;
    m_annotTool = AnnotTool::None;
    m_mode = Mode::Normal;
    Tool hareket = Tool::Rect;
    switch (t) {
    case EditTool::TextEdit: case EditTool::ParagraphEdit: hareket = Tool::Click; break;
    case EditTool::FieldSelect: case EditTool::ObjectSelect: hareket = Tool::Select; break;
    default: hareket = Tool::Rect; break;
    }
    m_view->clearSelection();
    m_view->setTool(hareket);
    m_view->setPreview(Preview::Box);
    if (t == EditTool::FieldSelect || (t >= EditTool::FieldText && t <= EditTool::FieldDate))
        setShowFields(true);
}

void DocumentTab::objectMenu(int page, QPointF pos, QPoint global)
{
    const int k = objects::hitTest(*m_doc, page, pos, 2.0 / qMax(0.25, m_view->zoom()));
    if (k < 0)
        return;
    m_view->setSelection(page, k + 1);
    const auto l = objects::list(*m_doc, page);
    if (k >= l.size())
        return;
    QMenu m(this);
    m.addSection(objects::kindName(l[k].kind));
    auto ekle = [&](const QString &ikon, const QString &ad, const QString &cmd) {
        m.addAction(icon(ikon), ad, this, [this, cmd] { objectCommand(cmd); });
    };
    ekle(QStringLiteral("angle-double-up"), tr("En Öne Getir"), QStringLiteral("on"));
    ekle(QStringLiteral("angle-up"), tr("Bir Öne Getir"), QStringLiteral("ileri"));
    ekle(QStringLiteral("angle-down"), tr("Bir Arkaya Gönder"), QStringLiteral("geri"));
    ekle(QStringLiteral("angle-double-down"), tr("En Arkaya Gönder"), QStringLiteral("arka"));
    m.addSeparator();
    ekle(QStringLiteral("clone"), tr("Çoğalt"), QStringLiteral("cogalt"));
    if (l[k].kind == objects::Kind::Path || l[k].kind == objects::Kind::Text) {
        ekle(QStringLiteral("fill-drip"), tr("Dolgu Rengi…"), QStringLiteral("renk"));
        ekle(QStringLiteral("pen"), tr("Çizgi Rengi…"), QStringLiteral("cizgi_renk"));
    }
    ekle(QStringLiteral("adjust"), tr("Saydamlık…"), QStringLiteral("saydam"));
    if (l[k].kind == objects::Kind::Image || l[k].kind == objects::Kind::InlineImage) {
        m.addSeparator();
        ekle(QStringLiteral("exchange-alt"), tr("Resmi Değiştir…"), QStringLiteral("resim_degis"));
        ekle(QStringLiteral("save"), tr("Resmi Dışa Aktar…"), QStringLiteral("resim_kaydet"));
    }
    m.addSeparator();
    ekle(QStringLiteral("trash-alt"), tr("Sil"), QStringLiteral("sil"));
    m.exec(global);
}

void DocumentTab::objectCommand(const QString &cmd)
{
    const int page = m_view->selectedPage(), id = m_view->selectedId();
    if (page < 0 || id <= 0)
        return;
    const int k = id - 1;
    try {
        if (cmd == QLatin1String("sil")) {
            m_view->clearSelection();
            run([&] { objects::remove(*m_doc, page, {k}); }, tr("Nesne silindi."));
        } else if (cmd == QLatin1String("on") || cmd == QLatin1String("arka") || cmd == QLatin1String("ileri") || cmd == QLatin1String("geri")) {
            const auto o = cmd == QLatin1String("on") ? objects::Order::Front : cmd == QLatin1String("arka") ? objects::Order::Back
                           : cmd == QLatin1String("ileri") ? objects::Order::Forward : objects::Order::Backward;
            m_view->clearSelection();
            run([&] { objects::reorder(*m_doc, page, {k}, o); }, tr("Nesne sırası değiştirildi."));
        } else if (cmd == QLatin1String("cogalt")) {
            QList<int> yeni;
            run([&] { yeni = objects::duplicate(*m_doc, page, {k}); }, tr("Nesne çoğaltıldı."));
            if (!yeni.isEmpty())
                m_view->setSelection(page, yeni.first() + 1);
        } else if (cmd == QLatin1String("renk") || cmd == QLatin1String("cizgi_renk")) {
            const QColor c = QColorDialog::getColor(Qt::black, this, tr("Renk seçin"));
            if (!c.isValid())
                return;
            run([&] {
                if (cmd == QLatin1String("renk"))
                    objects::setColors(*m_doc, page, {k}, c, QColor());
                else
                    objects::setColors(*m_doc, page, {k}, QColor(), c);
            }, tr("Renk değiştirildi."));
        } else if (cmd == QLatin1String("saydam")) {
            bool ok = false;
            const int v = QInputDialog::getInt(this, tr("Saydamlık"), tr("Opaklık (%)"), 100, 0, 100, 5, &ok);
            if (ok)
                run([&] { objects::setOpacity(*m_doc, page, {k}, v / 100.0); }, tr("Saydamlık uygulandı."));
        } else if (cmd == QLatin1String("resim_degis")) {
            const QString yol = QFileDialog::getOpenFileName(this, tr("Yeni resim"), {}, tr("Resimler (*.png *.jpg *.jpeg *.bmp *.tif *.tiff *.webp)"));
            if (yol.isEmpty())
                return;
            const QImage im(yol);
            if (im.isNull()) {
                warn(this, tr("Resim açılamadı."));
                return;
            }
            run([&] { objects::replaceImage(*m_doc, page, k, im); }, tr("Resim değiştirildi."));
        } else if (cmd == QLatin1String("resim_kaydet")) {
            const QString yol = QFileDialog::getSaveFileName(this, tr("Resmi kaydet"), QStringLiteral("resim.png"), tr("PNG (*.png);;JPEG (*.jpg)"));
            if (yol.isEmpty())
                return;
            const QImage im = objects::extractImage(*m_doc, page, k);
            if (im.isNull() || !im.save(yol))
                warn(this, tr("Resim kaydedilemedi."));
            else
                emit status(tr("Resim kaydedildi."), 3000);
        }
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
    }
}

void DocumentTab::setShowFields(bool on)
{
    m_showFields = on;
    m_fieldRects.clear();
    m_view->viewport()->update();
}

void DocumentTab::editTextAt(int page, QPointF pos, bool paragraph)
{
    edit::TextBlock b;
    try {
        b = edit::textBlockAt(*m_doc, page, pos, paragraph);
    } catch (const std::exception &e) {
        warn(this, QString::fromUtf8(e.what()));
        return;
    }
    if (!b.valid()) {
        emit status(tr("Burada düzenlenebilir metin yok. Taranmış sayfalarda önce OCR uygulayın."), 5000);
        return;
    }
    const QString aile = b.mono ? tr("Sabit genişlik") : b.serif ? tr("Tırnaklı (serif)") : tr("Tırnaksız (sans)");
    QVariantMap v = askForm(this, paragraph ? tr("Paragrafı Düzenle") : tr("Metni Düzenle"),
                            {{Field::MultiLine, QStringLiteral("t"), tr("Metin"), b.text},
                             {Field::Real, QStringLiteral("b"), tr("Yazı boyutu (pt)"), b.fontSize, {}, {}, 3, 200},
                             {Field::Color, QStringLiteral("r"), tr("Renk"), b.color},
                             {Field::Choice, QStringLiteral("a"), tr("Yazı tipi"), aile,
                              {tr("Tırnaksız (sans)"), tr("Tırnaklı (serif)"), tr("Sabit genişlik")}},
                             {Field::Check, QStringLiteral("k"), tr("Kalın"), b.bold},
                             {Field::Check, QStringLiteral("i"), tr("İtalik"), b.italic},
                             {Field::Check, QStringLiteral("o"), tr("Özgün yazı tipini koru (mümkünse)"), !b.fontRes.isEmpty()}},
                            tr("Özgün yazı tipi: %1. \"Özgün yazı tipini koru\" açıkken, yeni metindeki tüm harfler bu yazı tipinde "
                               "varsa metin aynı yazı tipiyle yazılır; eksik harf varsa ya da kalın/italik/yazı tipi ailesini "
                               "değiştirirseniz seçilen standart yazı tipi kullanılır.").arg(b.fontName.isEmpty() ? tr("bilinmiyor") : b.fontName),
                            520);
    if (v.isEmpty())
        return;
    edit::TextBlock y = b;
    y.text = v[QStringLiteral("t")].toString();
    y.fontSize = v[QStringLiteral("b")].toDouble();
    y.color = v[QStringLiteral("r")].value<QColor>();
    const QString sa = v[QStringLiteral("a")].toString();
    y.serif = sa == tr("Tırnaklı (serif)");
    y.mono = sa == tr("Sabit genişlik");
    y.bold = v[QStringLiteral("k")].toBool();
    y.italic = v[QStringLiteral("i")].toBool();
    y.keepFont = v[QStringLiteral("o")].toBool();
    y.rect = QRectF();
    edit::ReplaceReport rapor;
    if (run([&] { rapor = edit::replaceTextBlock(*m_doc, b, y); }))
        emit status(rapor.note.isEmpty() ? tr("Metin güncellendi.") : tr("Metin güncellendi. %1").arg(rapor.note), 7000);
}

bool DocumentTab::handleEditRect(int page, QRectF rect, bool clicked)
{
    using forms::FieldType;
    auto alanBoyutu = [&](QSizeF s) {
        if (clicked || rect.width() < 4 || rect.height() < 4)
            rect = fitOnPage(page, QRectF(rect.topLeft(), s));
    };
    int id = 0;
    switch (m_editTool) {
    case EditTool::ObjectDelete: {
        if (clicked)
            return false;
        QVariantMap v = askForm(this, tr("Alandaki İçeriği Sil"),
                                {{Field::Check, QStringLiteral("m"), tr("Metin"), true},
                                 {Field::Check, QStringLiteral("r"), tr("Resimler (alana dokunan resimler tamamen silinir)"), true},
                                 {Field::Check, QStringLiteral("c"), tr("Çizimler ve şekiller"), true}});
        if (v.isEmpty())
            return true;
        run([&] {
            edit::deleteContent(*m_doc, page, rect, v[QStringLiteral("m")].toBool(), v[QStringLiteral("r")].toBool(),
                                v[QStringLiteral("c")].toBool());
        }, tr("Alandaki içerik silindi."));
        return true;
    }
    case EditTool::InsertImage: {
        const QImage img = pendingImage ? pendingImage() : QImage();
        if (img.isNull())
            return true;
        const double oran = double(img.height()) / qMax(1, img.width());
        QRectF kutu;
        if (clicked || rect.width() < 8) {
            const double w = qMin(250.0, img.width() * 0.75);
            kutu = QRectF(rect.topLeft(), QSizeF(w, w * oran));
        } else {
            double w = rect.width(), h = w * oran;
            if (h > rect.height()) {
                h = rect.height();
                w = h / oran;
            }
            kutu = QRectF(rect.topLeft(), QSizeF(w, h));
        }
        run([&] { marks::insertImage(*m_doc, page, fitOnPage(page, kutu), img); }, tr("Resim eklendi."));
        return true;
    }
    case EditTool::InsertText: {
        QVariantMap v = askForm(this, tr("Metin Ekle"),
                                {{Field::MultiLine, QStringLiteral("t"), tr("Metin"), QString()},
                                 {Field::Real, QStringLiteral("b"), tr("Yazı boyutu (pt)"), 12, {}, {}, 3, 200},
                                 {Field::Color, QStringLiteral("r"), tr("Renk"), QColor(Qt::black)},
                                 {Field::Choice, QStringLiteral("a"), tr("Yazı tipi"), tr("Tırnaksız (sans)"),
                                  {tr("Tırnaksız (sans)"), tr("Tırnaklı (serif)"), tr("Sabit genişlik")}},
                                 {Field::Check, QStringLiteral("k"), tr("Kalın"), false}},
                                tr("Metin sayfa içeriğine eklenir (yorum değildir)."));
        if (v.isEmpty() || v[QStringLiteral("t")].toString().trimmed().isEmpty())
            return true;
        const QString sa = v[QStringLiteral("a")].toString();
        const QString aile = sa == tr("Tırnaklı (serif)") ? QStringLiteral("serif") : sa == tr("Sabit genişlik") ? QStringLiteral("monospace") : QStringLiteral("sans-serif");
        QRectF kutu = rect;
        if (clicked || rect.width() < 20)
            kutu = QRectF(rect.topLeft(), QSizeF(m_doc->pageSize(page).width() - rect.left() - 20, 20));
        run([&] {
            marks::insertText(*m_doc, page, kutu, v[QStringLiteral("t")].toString(), v[QStringLiteral("b")].toDouble(),
                              v[QStringLiteral("r")].value<QColor>(), aile, v[QStringLiteral("k")].toBool());
        }, tr("Metin eklendi."));
        return true;
    }
    case EditTool::Redact:
        if (clicked)
            return false;
        run([&] { edit::markRedactions(*m_doc, page, {rect}); },
            tr("Alan karartma için işaretlendi. Kalıcı olarak silmek için 'Tümünü Uygula'yı kullanın."));
        return true;
    case EditTool::SignArea:
        alanBoyutu(QSizeF(180, 60));
        if (signRequest)
            signRequest(page, rect, 0);
        return true;
    case EditTool::FieldText: case EditTool::FieldDate: case EditTool::FieldButton: case EditTool::FieldCheck:
    case EditTool::FieldRadio: case EditTool::FieldList: case EditTool::FieldCombo: case EditTool::FieldSignature: {
        static const QHash<int, QPair<FieldType, QSizeF>> turler = {
            {int(EditTool::FieldText), {FieldType::Text, QSizeF(160, 22)}},
            {int(EditTool::FieldDate), {FieldType::Date, QSizeF(100, 22)}},
            {int(EditTool::FieldButton), {FieldType::PushButton, QSizeF(90, 24)}},
            {int(EditTool::FieldCheck), {FieldType::CheckBox, QSizeF(14, 14)}},
            {int(EditTool::FieldRadio), {FieldType::Radio, QSizeF(14, 14)}},
            {int(EditTool::FieldList), {FieldType::ListBox, QSizeF(150, 64)}},
            {int(EditTool::FieldCombo), {FieldType::ComboBox, QSizeF(150, 22)}},
            {int(EditTool::FieldSignature), {FieldType::Signature, QSizeF(180, 56)}},
        };
        const auto tur = turler.value(int(m_editTool));
        alanBoyutu(tur.second);
        QString ad;
        QStringList secenekler;
        if (tur.first == FieldType::Radio) {
            bool ok = false;
            ad = QInputDialog::getText(this, tr("Radyo Düğmesi"), tr("Grup adı (aynı gruptaki düğmelerden yalnızca biri seçilir):"),
                                       QLineEdit::Normal, m_lastRadioGroup.isEmpty() ? QStringLiteral("Grup1") : m_lastRadioGroup, &ok);
            if (!ok || ad.trimmed().isEmpty())
                return true;
            m_lastRadioGroup = ad.trimmed();
        } else if (tur.first == FieldType::ListBox || tur.first == FieldType::ComboBox) {
            bool ok = false;
            const QString s = askText(this, tr("Seçenekler"), tr("Her satıra bir seçenek yazın:"), tr("Seçenek 1\nSeçenek 2\nSeçenek 3"), true, &ok);
            if (!ok)
                return true;
            for (const QString &x : s.split(QLatin1Char('\n')))
                if (!x.trimmed().isEmpty())
                    secenekler.append(x.trimmed());
        }
        run([&] { id = forms::create(*m_doc, page, rect, tur.first, ad, secenekler); });
        if (id) {
            forms::FieldInfo f;
            forms::find(*m_doc, page, id, f);
            created(page, id, tr("Alan eklendi: %1 (çift tıklayarak özelliklerini düzenleyin)").arg(f.name));
        }
        return true;
    }
    default:
        return false;
    }
}

void DocumentTab::commitFieldEditor()
{
    if (!m_fieldEditor)
        return;
    QWidget *e = m_fieldEditor;
    m_fieldEditor = nullptr;
    const int page = e->property("sayfa").toInt(), id = e->property("alan").toInt();
    QString deger;
    if (auto *le = qobject_cast<QLineEdit *>(e))
        deger = le->text();
    else if (auto *pe = qobject_cast<QPlainTextEdit *>(e))
        deger = pe->toPlainText();
    const bool degisti = deger != e->property("eski").toString() && !e->property("iptal").toBool();
    e->hide();
    e->deleteLater();
    if (degisti)
        run([&] { forms::setValue(*m_doc, page, id, deger); });
}

bool DocumentTab::fillField(int page, QPointF pos)
{
    if (!m_doc->isPdf())
        return false;
    int id = 0;
    forms::FieldInfo f;
    try {
        id = forms::hitTest(*m_doc, page, pos);
        if (!id || !forms::find(*m_doc, page, id, f))
            return false;
    } catch (const std::exception &) {
        return false;
    }
    using forms::FieldType;
    if (f.readOnly && f.type != FieldType::Signature) {
        emit status(tr("Bu alan salt okunur."), 3000);
        return true;
    }
    switch (f.type) {
    case FieldType::CheckBox:
        run([&] { forms::setChecked(*m_doc, page, id, !f.checked); });
        return true;
    case FieldType::Radio:
        if (!f.checked)
            run([&] { forms::setChecked(*m_doc, page, id, true); });
        return true;
    case FieldType::ComboBox: case FieldType::ListBox: {
        QMenu m(this);
        for (const QString &o : f.options) {
            QAction *x = m.addAction(o);
            x->setCheckable(true);
            x->setChecked(o == f.value);
        }
        const QRectF v = m_view->pageRectInView(page);
        QAction *secilen = m.exec(m_view->viewport()->mapToGlobal(QPoint(int(v.left() + f.rect.left() * m_view->zoom()),
                                                                          int(v.top() + f.rect.bottom() * m_view->zoom()))));
        if (secilen && secilen->text() != f.value) {
            const QString deger = secilen->text();
            run([&] { forms::setValue(*m_doc, page, id, deger); });
        }
        return true;
    }
    case FieldType::Signature:
        if (f.isSigned)
            emit status(tr("Bu alan imzalanmış. Ayrıntılar için Koruma > Tüm İmzaları Doğrula."), 5000);
        else if (signRequest)
            signRequest(page, f.rect, id);
        return true;
    case FieldType::Text: case FieldType::Date: {
        const QRectF sayfa = m_view->pageRectInView(page);
        const QRect g = QRectF(sayfa.topLeft() + f.rect.topLeft() * m_view->zoom(), f.rect.size() * m_view->zoom()).toRect();
        QWidget *e = nullptr;
        if (f.multiline) {
            auto *pe = new QPlainTextEdit(f.value, m_view->viewport());
            e = pe;
        } else {
            auto *le = new QLineEdit(f.value, m_view->viewport());
            if (f.maxLength > 0)
                le->setMaxLength(f.maxLength);
            if (f.password)
                le->setEchoMode(QLineEdit::Password);
            if (f.type == FieldType::Date)
                le->setPlaceholderText(f.dateFormat.isEmpty() ? QStringLiteral("gg.aa.yyyy") : f.dateFormat);
            le->setAlignment(f.alignment == 1 ? Qt::AlignCenter : f.alignment == 2 ? Qt::AlignRight : Qt::AlignLeft);
            connect(le, &QLineEdit::returnPressed, this, &DocumentTab::commitFieldEditor);
            connect(le, &QLineEdit::editingFinished, this, &DocumentTab::commitFieldEditor);
            le->selectAll();
            e = le;
        }
        QFont yazi = e->font();
        yazi.setPixelSize(qMax(8, qRound((f.fontSize > 0 ? f.fontSize : qMin(12.0, f.rect.height() * 0.65)) * m_view->zoom())));
        e->setFont(yazi);
        e->setStyleSheet(QStringLiteral("background:#fffff0; border:1px solid #3a78d8;"));
        e->setProperty("sayfa", page);
        e->setProperty("alan", id);
        e->setProperty("eski", f.value);
        e->setGeometry(g.adjusted(0, 0, 0, f.multiline ? 0 : qMax(0, 22 - g.height())));
        e->show();
        e->setFocus();
        m_fieldEditor = e;
        return true;
    }
    default:
        return false;
    }
}

void DocumentTab::editField(int page, int id)
{
    forms::FieldInfo f;
    try {
        if (!forms::find(*m_doc, page, id, f))
            return;
    } catch (const std::exception &) {
        return;
    }
    using forms::FieldType;
    const QStringList hizalar = {tr("Sol"), tr("Orta"), tr("Sağ")};
    std::vector<Field> alanlar = {
        {Field::Section, QString(), tr("Genel — %1").arg(forms::typeName(f.type))},
        {Field::Text, QStringLiteral("ad"), tr("Ad"), f.name},
        {Field::Text, QStringLiteral("ipucu"), tr("Araç ipucu"), f.tooltip},
        {Field::Check, QStringLiteral("salt"), tr("Salt okunur"), f.readOnly},
        {Field::Check, QStringLiteral("zorunlu"), tr("Zorunlu"), f.required},
    };
    if (f.type == FieldType::Text || f.type == FieldType::Date || f.type == FieldType::ComboBox || f.type == FieldType::ListBox)
        alanlar.push_back({Field::Text, QStringLiteral("dv"), tr("Varsayılan değer"), f.defaultValue});
    if (f.type == FieldType::Text) {
        alanlar.push_back({Field::Check, QStringLiteral("cok"), tr("Çok satırlı"), f.multiline});
        alanlar.push_back({Field::Check, QStringLiteral("parola"), tr("Parola alanı"), f.password});
        alanlar.push_back({Field::Integer, QStringLiteral("uz"), tr("En fazla karakter (0 = sınırsız)"), f.maxLength, {}, {}, 0, 10000});
        alanlar.push_back({Field::Check, QStringLiteral("tarak"), tr("Karakter kutuları (tarak; en fazla karakter gerekir)"), f.comb});
    }
    if (f.type == FieldType::Date)
        alanlar.push_back({Field::Choice, QStringLiteral("tb"), tr("Tarih biçimi"), f.dateFormat,
                           {QStringLiteral("dd.mm.yyyy"), QStringLiteral("dd/mm/yyyy"), QStringLiteral("yyyy-mm-dd"), QStringLiteral("mm/dd/yyyy")}});
    if (f.type == FieldType::ComboBox || f.type == FieldType::ListBox) {
        alanlar.push_back({Field::MultiLine, QStringLiteral("sec"), tr("Seçenekler (satır başına bir)"), f.options.join(QLatin1Char('\n'))});
        if (f.type == FieldType::ComboBox)
            alanlar.push_back({Field::Check, QStringLiteral("duz"), tr("Kullanıcı kendi değerini yazabilir"), f.editable});
        else
            alanlar.push_back({Field::Check, QStringLiteral("coklu"), tr("Çoklu seçim"), f.multiSelect});
    }
    if (f.type == FieldType::PushButton)
        alanlar.push_back({Field::Text, QStringLiteral("yazi"), tr("Düğme yazısı"), f.caption});
    alanlar.push_back({Field::Section, QString(), tr("Görünüm")});
    if (f.type != FieldType::CheckBox && f.type != FieldType::Radio && f.type != FieldType::Signature)
        alanlar.push_back({Field::Choice, QStringLiteral("hiza"), tr("Hizalama"), hizalar.value(f.alignment), hizalar});
    alanlar.push_back({Field::Real, QStringLiteral("boyut"), tr("Yazı boyutu (0 = otomatik)"), f.fontSize, {}, {}, 0, 144});
    alanlar.push_back({Field::Color, QStringLiteral("metin"), tr("Metin rengi"), f.textColor});
    alanlar.push_back({Field::Color, QStringLiteral("kenar"), tr("Kenarlık rengi"), f.borderColor, {QStringLiteral("yok")}});
    alanlar.push_back({Field::Color, QStringLiteral("dolgu"), tr("Dolgu rengi"), f.fillColor, {QStringLiteral("yok")}});
    alanlar.push_back({Field::Real, QStringLiteral("kal"), tr("Kenarlık kalınlığı"), f.borderWidth, {}, {}, 0, 10});
    QVariantMap v = askForm(this, tr("Alan Özellikleri"), alanlar, QString(), 460, tr("Alanı Sil"));
    if (v.isEmpty())
        return;
    if (v.value(QStringLiteral("__ekstra")).toBool()) {
        m_view->clearSelection();
        run([&] { forms::remove(*m_doc, page, id); }, tr("Alan silindi."));
        return;
    }
    f.name = v.value(QStringLiteral("ad"), f.name).toString();
    f.tooltip = v.value(QStringLiteral("ipucu")).toString();
    f.readOnly = v.value(QStringLiteral("salt")).toBool();
    f.required = v.value(QStringLiteral("zorunlu")).toBool();
    f.defaultValue = v.value(QStringLiteral("dv"), f.defaultValue).toString();
    f.multiline = v.value(QStringLiteral("cok"), f.multiline).toBool();
    f.password = v.value(QStringLiteral("parola"), f.password).toBool();
    f.maxLength = v.value(QStringLiteral("uz"), f.maxLength).toInt();
    f.comb = v.value(QStringLiteral("tarak"), f.comb).toBool();
    f.dateFormat = v.value(QStringLiteral("tb"), f.dateFormat).toString();
    if (v.contains(QStringLiteral("sec"))) {
        f.options.clear();
        for (const QString &x : v.value(QStringLiteral("sec")).toString().split(QLatin1Char('\n')))
            if (!x.trimmed().isEmpty())
                f.options.append(x.trimmed());
    }
    f.editable = v.value(QStringLiteral("duz"), f.editable).toBool();
    f.multiSelect = v.value(QStringLiteral("coklu"), f.multiSelect).toBool();
    f.caption = v.value(QStringLiteral("yazi"), f.caption).toString();
    if (v.contains(QStringLiteral("hiza")))
        f.alignment = int(hizalar.indexOf(v.value(QStringLiteral("hiza")).toString()));
    f.fontSize = v.value(QStringLiteral("boyut")).toDouble();
    f.textColor = v.value(QStringLiteral("metin")).value<QColor>();
    f.borderColor = v.value(QStringLiteral("kenar")).value<QColor>();
    f.fillColor = v.value(QStringLiteral("dolgu")).value<QColor>();
    f.borderWidth = v.value(QStringLiteral("kal")).toDouble();
    run([&] { forms::setProperties(*m_doc, page, id, f); }, tr("Alan özellikleri güncellendi."));
}

} // namespace pa::ui
