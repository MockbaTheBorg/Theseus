// SPDX-License-Identifier: AGPL-3.0-or-later
#include "about.h"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QImageReader>
#include <QLabel>
#include <QPixmap>
#include <QVBoxLayout>

#include "theme.h"

QString logo_file(const QString &variant) {
    const QString name = qApp->property("logo").toString();
    return ":/logos/" + (name.isEmpty() ? QString("theseus") : name) + variant + (Theme::current().dark() ? "-light" : "") + ".svg";
}

QIcon logo_icon() { return QIcon(logo_file()); }

void show_about(QWidget *parent, const QString &title, const QString &text) {
    QDialog box(parent);
    box.setWindowTitle("About " + title);
    auto *column = new QVBoxLayout(&box);
    column->setSpacing(12);
    column->setContentsMargins(28, 24, 28, 16);
    QImageReader reader(logo_file("-wordmark"));
    QSize size = reader.size();
    size.scale(QSize(260, 260), Qt::KeepAspectRatio);
    reader.setScaledSize(size * box.devicePixelRatio());
    QPixmap picture = QPixmap::fromImage(reader.read());
    picture.setDevicePixelRatio(box.devicePixelRatio());
    auto *logo = new QLabel;
    logo->setPixmap(picture);
    logo->setAlignment(Qt::AlignCenter);
    column->addWidget(logo);
    // The logo says Theseus already; another program names itself.
    const QString name = title == "Theseus" ? QString() : "<b>" + title.toHtmlEscaped() + "</b><br>";
    auto *words = new QLabel("<p align=center>" + name + "Version " THESEUS_VERSION "</p>" + text);
    words->setWordWrap(true);
    words->setTextFormat(Qt::RichText);
    words->setOpenExternalLinks(true);
    words->setMinimumWidth(360);
    column->addWidget(words);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &box, &QDialog::reject);
    column->addWidget(buttons);
    box.exec();
}
