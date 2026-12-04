#include "ui/PageView.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScrollBar>
#include <QWheelEvent>
#include <cmath>

#include "core/Document.h"
#include "ui/Icons.h"
#include "ui/Theme.h"

namespace pa::ui {

namespace {
constexpr int ARALIK = 14;
constexpr int KENAR = 18;
constexpr qint64 ONBELLEK_PIKSEL = 120LL * 1000 * 1000 / 4; // ~120 MB
}

PageView::PageView(QWidget *parent) : QAbstractScrollArea(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setMouseTracking(true);
    verticalScrollBar()->setSingleStep(40);
    horizontalScrollBar()->setSingleStep(40);
    setFrameShape(QFrame::NoFrame);
}

void PageView::setDocument(Document *doc)
{
    m_doc = doc;
    m_singlePage = 0;
    documentChanged();
}

void PageView::documentChanged()
{
    m_cache.clear();
    m_lru.clear();
    m_cacheRevision = m_doc ? m_doc->revision() : 0;
    if (m_doc && m_singlePage >= m_doc->pageCount())
        m_singlePage = qMax(0, m_doc->pageCount() - 1);
    if (m_fit != Fit::None)
        applyFit();
    relayout();
    viewport()->update();
}

QPoint PageView::offset() const
{
    return QPoint(horizontalScrollBar()->value(), verticalScrollBar()->value());
}

// ---------------------------------------------------------------- yerleşim

void PageView::relayout()
{
    m_rects.clear();
    if (!m_doc || !m_doc->isOpen())
        return;
    const int n = m_doc->pageCount();
    QList<QSizeF> boyut;
    boyut.reserve(n);
    for (int i = 0; i < n; ++i)
        boyut.append(m_doc->pageSize(i) * m_zoom);
    const int gorunur = viewport()->width();
    m_rects = QList<QRectF>(n);

    if (m_layout == Layout::Single) {
        int s = qBound(0, m_singlePage, n - 1);
        double w = boyut[s].width(), h = boyut[s].height();
        double genislik = qMax(w + 2 * KENAR, double(gorunur));
        for (int i = 0; i < n; ++i)
            m_rects[i] = QRectF();
        m_rects[s] = QRectF((genislik - w) / 2, KENAR, w, h);
        m_contentSize = QSize(int(genislik), int(h + 2 * KENAR));
    } else {
        QList<QList<int>> satirlar;
        for (int i = 0; i < n; i += (m_layout == Layout::TwoUp ? 2 : 1)) {
            if (m_layout == Layout::TwoUp && i + 1 < n)
                satirlar.append(QList<int>{i, i + 1});
            else
                satirlar.append(QList<int>{i});
        }
        double genislik = gorunur;
        for (const auto &s : satirlar) {
            double t = 0;
            for (int i : s) t += boyut[i].width();
            genislik = qMax(genislik, t + ARALIK * (s.size() - 1) + 2 * KENAR);
        }
        double y = KENAR;
        for (const auto &s : satirlar) {
            double t = 0, yuk = 0;
            for (int i : s) { t += boyut[i].width(); yuk = qMax(yuk, boyut[i].height()); }
            t += ARALIK * (s.size() - 1);
            double x = (genislik - t) / 2;
            for (int i : s) {
                m_rects[i] = QRectF(x, y, boyut[i].width(), boyut[i].height());
                x += boyut[i].width() + ARALIK;
            }
            y += yuk + ARALIK;
        }
        m_contentSize = QSize(int(genislik), int(y + KENAR - ARALIK));
    }
    updateScrollBars();
}

void PageView::updateScrollBars()
{
    QSize vp = viewport()->size();
    horizontalScrollBar()->setRange(0, qMax(0, m_contentSize.width() - vp.width()));
    verticalScrollBar()->setRange(0, qMax(0, m_contentSize.height() - vp.height()));
    horizontalScrollBar()->setPageStep(vp.width());
    verticalScrollBar()->setPageStep(vp.height());
}

void PageView::applyFit()
{
    if (!m_doc || !m_doc->isOpen() || m_doc->pageCount() == 0 || m_fit == Fit::None)
        return;
    QSizeF s = m_doc->pageSize(currentPage());
    double vw = viewport()->width() - 2 * KENAR - 2;
    double vh = viewport()->height() - 2 * KENAR;
    if (m_layout == Layout::TwoUp)
        vw = (vw - ARALIK) / 2;
    double z = m_fit == Fit::Width ? vw / s.width() : qMin(vw / s.width(), vh / s.height());
    z = qBound(0.05, z, 16.0);
    if (std::abs(z - m_zoom) > 1e-4) {
        m_zoom = z;
        emit zoomChanged(m_zoom);
    }
}

void PageView::setZoom(double z, const QPoint &anchor)
{
    if (!m_doc)
        return;
    z = qBound(0.05, z, 16.0);
    // bağlantı noktasındaki sayfa konumunu koru
    QPoint a = anchor.x() >= 0 ? anchor : QPoint(viewport()->width() / 2, viewport()->height() / 3);
    int sayfa = -1;
    QPointF konum;
    bool var = viewToPage(a, sayfa, konum);
    m_zoom = z;
    m_fit = Fit::None;
    m_cache.clear();
    m_lru.clear();
    relayout();
    if (var) {
        QRectF r = m_rects[sayfa];
        horizontalScrollBar()->setValue(int(r.left() + konum.x() * m_zoom - a.x()));
        verticalScrollBar()->setValue(int(r.top() + konum.y() * m_zoom - a.y()));
    }
    viewport()->update();
    emit zoomChanged(m_zoom);
}

void PageView::setFit(Fit f)
{
    int sayfa = currentPage();
    m_fit = f;
    m_cache.clear();
    m_lru.clear();
    applyFit();
    relayout();
    goToPage(sayfa);
    viewport()->update();
}

void PageView::setLayout(Layout l)
{
    int sayfa = currentPage();
    m_layout = l;
    m_singlePage = sayfa;
    if (m_fit != Fit::None)
        applyFit();
    relayout();
    goToPage(sayfa);
    viewport()->update();
}

void PageView::resizeEvent(QResizeEvent *e)
{
    // Görünüm henüz gerçek boyutuna ulaşmadıysa (ilk gösterim) "geçerli sayfa" anlamsızdır.
    const bool gecerliBoyut = e->oldSize().width() > 100 && e->oldSize().height() > 100;
    int sayfa = gecerliBoyut ? currentPage() : 0;
    QAbstractScrollArea::resizeEvent(e);
    if (m_fit != Fit::None) {
        double once = m_zoom;
        applyFit();
        if (once != m_zoom) {
            m_cache.clear();
            m_lru.clear();
        }
    }
    relayout();
    if (m_fit != Fit::None && gecerliBoyut)
        goToPage(sayfa);
}

// ---------------------------------------------------------------- gezinme

int PageView::currentPage() const
{
    if (m_rects.isEmpty())
        return 0;
    if (m_layout == Layout::Single)
        return qBound(0, m_singlePage, int(m_rects.size()) - 1);
    double orta = verticalScrollBar()->value() + viewport()->height() * 0.35;
    for (int i = 0; i < m_rects.size(); ++i)
        if (m_rects[i].bottom() + ARALIK / 2.0 >= orta)
            return i;
    return int(m_rects.size()) - 1;
}

void PageView::checkCurrentPage()
{
    int n = currentPage();
    if (n != m_lastPage) {
        m_lastPage = n;
        emit currentPageChanged(n);
    }
}

void PageView::goToPage(int page, const QPointF &pagePos)
{
    if (m_rects.isEmpty())
        return;
    page = qBound(0, page, int(m_rects.size()) - 1);
    if (m_layout == Layout::Single && page != m_singlePage) {
        m_singlePage = page;
        relayout();
    }
    QRectF r = m_rects[page];
    if (pagePos.x() < 0) {
        verticalScrollBar()->setValue(int(r.top() - KENAR / 2));
    } else {
        QPointF p = r.topLeft() + pagePos * m_zoom;
        int vy = verticalScrollBar()->value(), vh = viewport()->height();
        if (p.y() < vy + 40 || p.y() > vy + vh - 60)
            verticalScrollBar()->setValue(int(p.y() - vh * 0.3));
        int vx = horizontalScrollBar()->value(), vw = viewport()->width();
        if (p.x() < vx || p.x() > vx + vw - 40)
            horizontalScrollBar()->setValue(int(p.x() - vw * 0.3));
    }
    viewport()->update();
    checkCurrentPage();
}

void PageView::scrollContentsBy(int, int)
{
    viewport()->update();
    checkCurrentPage();
}

QRectF PageView::pageRectInView(int page) const
{
    if (page < 0 || page >= m_rects.size())
        return {};
    return m_rects[page].translated(-offset());
}

bool PageView::viewToPage(const QPoint &p, int &page, QPointF &pos) const
{
    QPointF c = QPointF(p) + offset();
    for (int i = 0; i < m_rects.size(); ++i) {
        const QRectF &r = m_rects[i];
        if (!r.isNull() && r.adjusted(-4, -4, 4, 4).contains(c)) {
            page = i;
            QPointF yerel = (c - r.topLeft()) / m_zoom;
            QSizeF s = r.size() / m_zoom;
            pos = QPointF(qBound(0.0, yerel.x(), s.width()), qBound(0.0, yerel.y(), s.height()));
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- çizim

QPixmap PageView::pagePixmap(int page)
{
    if (m_doc->revision() != m_cacheRevision) {
        m_cache.clear();
        m_lru.clear();
        m_cacheRevision = m_doc->revision();
    }
    const double dpr = devicePixelRatioF();
    Anahtar k{page, int(std::lround(m_zoom * dpr * 1000)), m_invert, m_annots};
    auto it = m_cache.find(k);
    if (it != m_cache.end()) {
        m_lru.removeOne(k);
        m_lru.append(k);
        return *it;
    }
    QPixmap pm;
    try {
        pm = QPixmap::fromImage(m_doc->render(page, m_zoom * dpr, m_annots, m_invert));
    } catch (const std::exception &) {
        return {};
    }
    pm.setDevicePixelRatio(dpr);
    m_cache.insert(k, pm);
    m_lru.append(k);
    qint64 toplam = 0;
    for (const QPixmap &p : m_cache) toplam += qint64(p.width()) * p.height();
    while (toplam > ONBELLEK_PIKSEL && m_lru.size() > 2) {
        Anahtar eski = m_lru.takeFirst();
        QPixmap e = m_cache.take(eski);
        toplam -= qint64(e.width()) * e.height();
    }
    return pm;
}

void PageView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), isDarkTheme() ? QColor(0x1b, 0x1e, 0x23) : QColor(0x7d, 0x85, 0x90));
    if (!m_doc || !m_doc->isOpen())
        return;
    const QRect gorunen = viewport()->rect().translated(offset());
    for (int i = 0; i < m_rects.size(); ++i) {
        const QRectF &r = m_rects[i];
        if (r.isNull() || !r.intersects(gorunen))
            continue;
        QRectF v = r.translated(-offset());
        p.fillRect(v.translated(3, 3), QColor(0, 0, 0, 60));
        p.fillRect(v, m_invert ? Qt::black : Qt::white);
        QPixmap pm = pagePixmap(i);
        if (!pm.isNull())
            p.drawPixmap(v.topLeft(), pm);

        p.save();
        p.translate(v.topLeft());
        // arama vurguları
        for (int h = 0; h < m_hits.size(); ++h) {
            if (m_hits[h].first != i)
                continue;
            QRectF hr(m_hits[h].second.topLeft() * m_zoom, m_hits[h].second.size() * m_zoom);
            p.fillRect(hr, h == m_activeHit ? QColor(255, 120, 0, 140) : QColor(255, 210, 0, 90));
        }
        if (overlay)
            overlay(p, i, m_zoom);
        // sürükleme önizlemesi
        if (m_pressed && m_dragPage == i && m_tool != Tool::Hand && m_tool != Tool::Click) {
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(accentColor(), 1.5, m_tool == Tool::Snapshot ? Qt::DashLine : Qt::SolidLine));
            if (m_tool == Tool::Freehand && m_path.size() > 1) {
                QPainterPath yol(m_path.first() * m_zoom);
                for (const QPointF &q : m_path) yol.lineTo(q * m_zoom);
                p.drawPath(yol);
            } else if (m_tool == Tool::Line) {
                p.drawLine(m_dragStart * m_zoom, m_dragNow * m_zoom);
            } else {
                QRectF sr = QRectF(m_dragStart * m_zoom, m_dragNow * m_zoom).normalized();
                QColor dolgu = accentColor();
                dolgu.setAlpha(m_tool == Tool::TextSelect ? 60 : 30);
                p.fillRect(sr, dolgu);
                p.drawRect(sr);
            }
        }
        p.restore();
    }
}

void PageView::setHighlights(const QList<QPair<int, QRectF>> &hits, int active)
{
    m_hits = hits;
    m_activeHit = active;
    viewport()->update();
}

void PageView::setInvert(bool on)
{
    m_invert = on;
    viewport()->update();
}

void PageView::setShowAnnotations(bool on)
{
    m_annots = on;
    viewport()->update();
}

// ---------------------------------------------------------------- etkileşim

void PageView::setTool(Tool t)
{
    m_tool = t;
    updateCursor();
}

void PageView::updateCursor()
{
    switch (m_tool) {
    case Tool::Hand: viewport()->setCursor(Qt::OpenHandCursor); break;
    case Tool::TextSelect: viewport()->setCursor(Qt::IBeamCursor); break;
    case Tool::Click: viewport()->setCursor(Qt::ArrowCursor); break;
    default: viewport()->setCursor(Qt::CrossCursor); break;
    }
}

void PageView::wheelEvent(QWheelEvent *e)
{
    if (e->modifiers() & Qt::ControlModifier) {
        double k = e->angleDelta().y() > 0 ? 1.12 : 1 / 1.12;
        setZoom(m_zoom * k, e->position().toPoint());
        e->accept();
        return;
    }
    if (m_layout == Layout::Single && m_doc) {
        QScrollBar *sb = verticalScrollBar();
        bool asagi = e->angleDelta().y() < 0;
        if (asagi && sb->value() >= sb->maximum() && m_singlePage < m_doc->pageCount() - 1) {
            goToPage(m_singlePage + 1);
            sb->setValue(0);
            return;
        }
        if (!asagi && sb->value() <= 0 && m_singlePage > 0) {
            goToPage(m_singlePage - 1);
            sb->setValue(sb->maximum());
            return;
        }
    }
    QAbstractScrollArea::wheelEvent(e);
}

void PageView::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !m_doc)
        return;
    m_pressed = true;
    m_pressView = m_lastView = e->position().toPoint();
    m_scrollStart = offset();
    QPointF pos;
    m_dragPage = -1;
    if (viewToPage(m_pressView, m_dragPage, pos)) {
        m_dragStart = m_dragNow = pos;
        m_path = {pos};
    }
    if (m_tool == Tool::Hand)
        viewport()->setCursor(Qt::ClosedHandCursor);
}

void PageView::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint v = e->position().toPoint();
    if (!m_pressed)
        return;
    if (m_tool == Tool::Hand) {
        QPoint d = v - m_pressView;
        horizontalScrollBar()->setValue(m_scrollStart.x() - d.x());
        verticalScrollBar()->setValue(m_scrollStart.y() - d.y());
        return;
    }
    if (m_dragPage < 0)
        return;
    QRectF r = m_rects[m_dragPage].translated(-offset());
    QPointF yerel = (QPointF(v) - r.topLeft()) / m_zoom;
    QSizeF s = r.size() / m_zoom;
    m_dragNow = QPointF(qBound(0.0, yerel.x(), s.width()), qBound(0.0, yerel.y(), s.height()));
    if (m_tool == Tool::Freehand)
        m_path.append(m_dragNow);
    m_lastView = v;
    viewport()->update();
}

void PageView::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || !m_pressed)
        return;
    m_pressed = false;
    updateCursor();
    const bool hareket = (e->position().toPoint() - m_pressView).manhattanLength() > 4;
    const int sayfa = m_dragPage;
    viewport()->update();
    if (sayfa < 0)
        return;
    if (m_tool == Tool::Hand || m_tool == Tool::Click || !hareket) {
        if (!hareket)
            emit clicked(sayfa, m_dragStart, e->modifiers());
        if (m_tool == Tool::Zoom && !hareket)
            setZoom(m_zoom * 1.5, m_pressView);
        return;
    }
    switch (m_tool) {
    case Tool::Line:
        emit lineDrawn(sayfa, m_dragStart, m_dragNow);
        break;
    case Tool::Freehand:
        emit freehandDrawn(sayfa, m_path);
        break;
    case Tool::Zoom: {
        QRectF r = QRectF(m_dragStart, m_dragNow).normalized();
        double z = qMin(viewport()->width() / qMax(r.width(), 10.0), viewport()->height() / qMax(r.height(), 10.0)) * 0.9;
        setZoom(z);
        goToPage(sayfa, r.topLeft());
        break;
    }
    default:
        emit rectSelected(m_tool, sayfa, QRectF(m_dragStart, m_dragNow).normalized());
        break;
    }
}

void PageView::mouseDoubleClickEvent(QMouseEvent *e)
{
    int sayfa;
    QPointF pos;
    if (viewToPage(e->position().toPoint(), sayfa, pos))
        emit doubleClicked(sayfa, pos);
}

void PageView::contextMenuEvent(QContextMenuEvent *e)
{
    int sayfa;
    QPointF pos;
    if (viewToPage(e->pos(), sayfa, pos))
        emit contextMenuAt(sayfa, pos, e->globalPos());
}

void PageView::keyPressEvent(QKeyEvent *e)
{
    if (!m_doc) {
        QAbstractScrollArea::keyPressEvent(e);
        return;
    }
    switch (e->key()) {
    case Qt::Key_PageDown:
        if (m_layout == Layout::Single) { goToPage(m_singlePage + 1); return; }
        break;
    case Qt::Key_PageUp:
        if (m_layout == Layout::Single) { goToPage(m_singlePage - 1); return; }
        break;
    case Qt::Key_Home:
        goToPage(0);
        return;
    case Qt::Key_End:
        goToPage(m_doc->pageCount() - 1);
        return;
    default:
        break;
    }
    QAbstractScrollArea::keyPressEvent(e);
}

} // namespace pa::ui
