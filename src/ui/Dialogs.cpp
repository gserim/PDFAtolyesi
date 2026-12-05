#include "ui/Dialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "ui/AnnotDialogs.h"

namespace pa::ui {

QVariantMap askForm(QWidget *parent, const QString &title, const std::vector<Field> &fields,
                    const QString &description, int minWidth, const QString &extraButton)
{
    bool ekstra = false;
    QDialog dlg(parent);
    dlg.setWindowTitle(title);
    auto *v = new QVBoxLayout(&dlg);
    if (!description.isEmpty()) {
        auto *l = new QLabel(description);
        l->setWordWrap(true);
        v->addWidget(l);
    }
    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    v->addLayout(form);
    std::vector<std::function<QVariant()>> okuyucular;
    for (const Field &f : fields) {
        QWidget *w = nullptr;
        switch (f.type) {
        case Field::Text:
        case Field::Password: {
            auto *e = new QLineEdit(f.value.toString());
            if (f.type == Field::Password)
                e->setEchoMode(QLineEdit::Password);
            e->setPlaceholderText(f.hint);
            okuyucular.push_back([e] { return QVariant(e->text()); });
            w = e;
            break;
        }
        case Field::MultiLine: {
            auto *e = new QPlainTextEdit(f.value.toString());
            e->setMinimumHeight(80);
            e->setPlaceholderText(f.hint);
            okuyucular.push_back([e] { return QVariant(e->toPlainText()); });
            w = e;
            break;
        }
        case Field::Integer: {
            auto *e = new QSpinBox;
            e->setRange(int(f.min), int(f.max));
            e->setValue(f.value.toInt());
            okuyucular.push_back([e] { return QVariant(e->value()); });
            w = e;
            break;
        }
        case Field::Real: {
            auto *e = new QDoubleSpinBox;
            e->setRange(f.min, f.max);
            e->setDecimals(2);
            e->setValue(f.value.toDouble());
            okuyucular.push_back([e] { return QVariant(e->value()); });
            w = e;
            break;
        }
        case Field::Choice: {
            auto *e = new QComboBox;
            e->addItems(f.choices);
            if (f.value.isValid())
                e->setCurrentText(f.value.toString());
            okuyucular.push_back([e] { return QVariant(e->currentText()); });
            w = e;
            break;
        }
        case Field::Check: {
            auto *e = new QCheckBox(f.label);
            e->setChecked(f.value.toBool());
            okuyucular.push_back([e] { return QVariant(e->isChecked()); });
            form->addRow(QString(), e);
            continue;
        }
        case Field::Section: {
            auto *l = new QLabel(QStringLiteral("<b>%1</b>").arg(f.label.toHtmlEscaped()));
            l->setContentsMargins(0, 6, 0, 0);
            okuyucular.push_back([] { return QVariant(); });
            form->addRow(l);
            continue;
        }
        case Field::Color: {
            auto *e = new ColorButton(f.choices.contains(QStringLiteral("yok")));
            e->setColor(f.value.value<QColor>());
            okuyucular.push_back([e] { return QVariant(e->color()); });
            w = e;
            break;
        }
        case Field::SaveFile:
        case Field::Folder: {
            auto *kutu = new QWidget;
            auto *h = new QHBoxLayout(kutu);
            h->setContentsMargins(0, 0, 0, 0);
            auto *e = new QLineEdit(f.value.toString());
            auto *d = new QPushButton(QObject::tr("Gözat…"));
            const QString filtre = f.choices.value(0);
            const bool klasor = f.type == Field::Folder;
            QObject::connect(d, &QPushButton::clicked, &dlg, [e, filtre, klasor, &dlg] {
                const QString y = klasor ? QFileDialog::getExistingDirectory(&dlg, QString(), e->text())
                                         : QFileDialog::getSaveFileName(&dlg, QString(), e->text(), filtre);
                if (!y.isEmpty())
                    e->setText(QDir::toNativeSeparators(y));
            });
            h->addWidget(e, 1);
            h->addWidget(d);
            okuyucular.push_back([e] { return QVariant(QDir::fromNativeSeparators(e->text().trimmed())); });
            w = kutu;
            break;
        }
        case Field::File: {
            auto *kutu = new QWidget;
            auto *h = new QHBoxLayout(kutu);
            h->setContentsMargins(0, 0, 0, 0);
            auto *e = new QLineEdit(f.value.toString());
            auto *d = new QPushButton(QObject::tr("Gözat…"));
            QString filtre = f.choices.value(0);
            QObject::connect(d, &QPushButton::clicked, &dlg, [e, filtre, &dlg] {
                QString y = QFileDialog::getOpenFileName(&dlg, QString(), e->text(), filtre);
                if (!y.isEmpty())
                    e->setText(y);
            });
            h->addWidget(e, 1);
            h->addWidget(d);
            okuyucular.push_back([e] { return QVariant(e->text().trimmed()); });
            w = kutu;
            break;
        }
        }
        if (!f.hint.isEmpty())
            w->setToolTip(f.hint);
        form->addRow(f.label + QLatin1Char(':'), w);
    }
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setText(QObject::tr("Tamam"));
    bb->button(QDialogButtonBox::Cancel)->setText(QObject::tr("İptal"));
    if (!extraButton.isEmpty()) {
        QPushButton *e = bb->addButton(extraButton, QDialogButtonBox::ResetRole);
        QObject::connect(e, &QPushButton::clicked, &dlg, [&] {
            ekstra = true;
            dlg.accept();
        });
    }
    QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(bb);
    dlg.setMinimumWidth(minWidth);
    if (dlg.exec() != QDialog::Accepted)
        return {};
    QVariantMap sonuc;
    for (size_t i = 0; i < fields.size(); ++i)
        if (!fields[i].key.isEmpty())
            sonuc.insert(fields[i].key, okuyucular[i]());
    if (ekstra)
        sonuc.insert(QStringLiteral("__ekstra"), true);
    return sonuc;
}

QString askPassword(QWidget *parent, const QString &fileName, bool *ok)
{
    return QInputDialog::getText(parent, QObject::tr("Parola"),
                                 QObject::tr("'%1' parola korumalı.\nParola:").arg(fileName),
                                 QLineEdit::Password, QString(), ok);
}

bool confirm(QWidget *parent, const QString &text)
{
    return QMessageBox::question(parent, QObject::tr("PDF Atölyesi"), text) == QMessageBox::Yes;
}

void info(QWidget *parent, const QString &text, const QString &title)
{
    QMessageBox::information(parent, title.isEmpty() ? QObject::tr("PDF Atölyesi") : title, text);
}

void warn(QWidget *parent, const QString &text, const QString &title)
{
    QMessageBox::warning(parent, title.isEmpty() ? QObject::tr("PDF Atölyesi") : title, text);
}

QString settingsDir(const QString &sub)
{
    QString kok = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir d(kok);
    d.mkpath(sub.isEmpty() ? QStringLiteral(".") : sub);
    return sub.isEmpty() ? kok : d.filePath(sub);
}

} // namespace pa::ui
