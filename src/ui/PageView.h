#pragma once
// Sayfa görüntüleyici: kesintisiz / tek / iki sayfa düzeni, yakınlaştırma, araç etkileşimi.
// Çizim yalnızca görünen sayfalar için yapılır ve önbelleğe alınır.

#include <QAbstractScrollArea>
#include <QHash>
#include <QList>
#include <QPixmap>
#include <QPointF>
#include <QTimer>
#include <QRectF>
#include <functional>

namespace pa {
class Document;
}

namespace pa::ui {

// Görüntüleyicinin fare hareketi türleri. Hangi açıklamanın oluşacağına DocumentTab karar verir.
enum class Tool {
    Hand, TextSelect, Snapshot, Zoom,
    Select,       // açıklama seç / taşı / boyutlandır
    Rect,         // alan çiz (tıklama da olur)
    Line,         // iki nokta arası çizgi
    Freehand,     // serbest çizim
    Click,        // yalnızca tıklama
    Poly          // tıklayarak nokta ekle, çift tık / Enter ile bitir
};

// Sürükleme önizlemesinin şekli
enum class Preview { Box, Ellipse, Line, Arrow, Highlight };

class PageView : public QAbstractScrollArea {
    Q_OBJECT
public:
    enum class Layout { Continuous, Single, TwoUp };
    enum class Fit { None, Width, Page };

    explicit PageView(QWidget *parent = nullptr);

    void setDocument(Document *doc);
    void documentChanged();           // içerik değişti: önbelleği boşalt, yeniden yerleştir

    double zoom() const { return m_zoom; }
    void setZoom(double z, const QPoint &anchor = QPoint(-1, -1));
    void setFit(Fit f);
    Fit fit() const { return m_fit; }
    Layout layout() const { return m_layout; }
    void setLayout(Layout l);

    int currentPage() const;
    void goToPage(int page, const QPointF &pagePos = QPointF(-1, -1));

    void setTool(Tool t);
    Tool tool() const { return m_tool; }
    void setPreview(Preview p) { m_preview = p; }
    void cancelPoly();

    // ---- açıklama seçimi (DocumentTab sağlar) ----
    std::function<int(int page, QPointF pos)> annotAt;          // 0 = yok
    std::function<QRectF(int page, int id)> annotBounds;        // boş = yok
    std::function<bool(int page, int id)> annotResizable;
    std::function<QString(int page, QPointF pos)> tooltipAt;
    void setSelection(int page, int id);
    void clearSelection();
    int selectedPage() const { return m_selPage; }
    int selectedId() const { return m_selId; }
    void setInvert(bool on);
    bool invert() const { return m_invert; }
    void setShowAnnotations(bool on);
    bool showAnnotations() const { return m_annots; }

    // Arama vurguları: (sayfa, dikdörtgen) ve etkin sonuç indeksi
    void setHighlights(const QList<QPair<int, QRectF>> &hits, int active);

    // Sayfa üzerine ek çizim (seçim kutuları vb.) için kanca
    std::function<void(QPainter &, int page, double zoom)> overlay;

    QRectF pageRectInView(int page) const;
    bool viewToPage(const QPoint &p, int &page, QPointF &pos) const;

signals:
    void currentPageChanged(int page);
    void zoomChanged(double zoom);
    void clicked(int page, QPointF pos, Qt::KeyboardModifiers mods);
    void doubleClicked(int page, QPointF pos);
    void rectSelected(Tool tool, int page, QRectF rect);
    void lineDrawn(int page, QPointF from, QPointF to);
    void freehandDrawn(int page, QList<QPointF> points);
    void contextMenuAt(int page, QPointF pos, QPoint globalPos);
    void textSelected(int page, QPointF from, QPointF to);
    void polyDrawn(int page, QList<QPointF> points);
    void annotTransformed(int page, int id, QRectF oldBox, QRectF newBox);
    void selectionChanged(int page, int id);
    void annotActivated(int page, int id);      // çift tık
    void deleteRequested();
    void escapePressed();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;

private:
    void relayout();
    void updateScrollBars();
    QPixmap pagePixmap(int page);
    void checkCurrentPage();
    void applyFit();
    void updateCursor();
    QPoint offset() const;
    QPointF clampToPage(int page, const QPoint &viewPos) const;
    int handleAt(const QPoint &viewPos) const;        // seçim tutamacı (0..7) ya da -1
    QRectF handleRect(int i, const QRectF &viewBox) const;
    void refreshSelectionRect();
    void checkHover();

    Document *m_doc = nullptr;
    double m_zoom = 1.0;
    Fit m_fit = Fit::Width;
    Layout m_layout = Layout::Continuous;
    Tool m_tool = Tool::Hand;
    bool m_invert = false;
    bool m_annots = true;
    int m_singlePage = 0;
    int m_lastPage = -1;
    QList<QRectF> m_rects;      // içerik koordinatında sayfa kutuları (piksel)
    QSize m_contentSize;

    // önbellek
    struct Anahtar {
        int page; int zoom; bool invert; bool annots;
        bool operator==(const Anahtar &o) const = default;
    };
    friend size_t qHash(const Anahtar &k, size_t seed) noexcept
    {
        return qHashMulti(seed, k.page, k.zoom, k.invert, k.annots);
    }
    QHash<Anahtar, QPixmap> m_cache;
    QList<Anahtar> m_lru;
    quint64 m_cacheRevision = 0;

    QList<QPair<int, QRectF>> m_hits;
    int m_activeHit = -1;

    // fare durumu
    bool m_pressed = false;
    QPoint m_pressView, m_lastView;
    QPoint m_scrollStart;
    int m_dragPage = -1;
    QPointF m_dragStart, m_dragNow;
    QList<QPointF> m_path;
    Preview m_preview = Preview::Box;

    // seçim
    int m_selPage = -1;
    int m_selId = 0;
    QRectF m_selRect;               // sayfa koordinatında
    enum class SelDrag { None, Move, Resize } m_selDrag = SelDrag::None;
    int m_handle = -1;
    QRectF m_selNew;
    bool m_panning = false;

    // çokgen
    QList<QPointF> m_poly;
    int m_polyPage = -1;
    QPointF m_hover;

    QTimer *m_hoverTimer = nullptr;
    QPoint m_hoverView;
};

} // namespace pa::ui
