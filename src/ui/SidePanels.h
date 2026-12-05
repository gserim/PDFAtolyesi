#pragma once
// Yan paneller: Özellikler (seçili yorum), Ekler ve Katmanlar.

#include <QPointer>
#include <QTimer>
#include <QWidget>

#include "core/Annotations.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;

namespace pa::ui {

class ColorButton;
class DocumentTab;

// Seçili yorumun özelliklerini gösterir ve değiştirir
class PropertiesPanel : public QWidget {
    Q_OBJECT
public:
    explicit PropertiesPanel(QWidget *parent = nullptr);
    void setTab(DocumentTab *tab);
    void showAnnot(int page, int id);

private:
    void clear(const QString &message);
    void apply();

    QPointer<DocumentTab> m_tab;
    int m_page = -1, m_id = 0;
    QLabel *m_title;
    QWidget *m_form;
    QLabel *m_type;
    QPlainTextEdit *m_contents;
    QLineEdit *m_author, *m_subject;
    ColorButton *m_color, *m_fill;
    QSpinBox *m_opacity;
    QDoubleSpinBox *m_width;
    QPushButton *m_apply;
    AnnotInfo m_info;
};

// Belge ekleri: listele, çıkar, ekle, kaldır
class AttachmentsPanel : public QWidget {
    Q_OBJECT
public:
    explicit AttachmentsPanel(QWidget *parent = nullptr);
    void setTab(DocumentTab *tab);
    void refresh();
    void addFiles();

private:
    void rebuild();
    void extractSelected();
    void removeSelected();
    void openSelected();

    QPointer<DocumentTab> m_tab;
    QTreeWidget *m_tree;
    QLabel *m_empty;
    QTimer m_timer;
};

// Katmanlar (isteğe bağlı içerik grupları)
class LayersPanel : public QWidget {
    Q_OBJECT
public:
    explicit LayersPanel(QWidget *parent = nullptr);
    void setTab(DocumentTab *tab);
    void refresh();

private:
    void rebuild();

    QPointer<DocumentTab> m_tab;
    QTreeWidget *m_tree;
    QLabel *m_empty;
    QTimer m_timer;
    bool m_building = false;
};

} // namespace pa::ui
