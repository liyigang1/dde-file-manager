// SPDX-FileCopyrightText: 2022 - 2023 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "imageview.h"

#include <dfm-base/utils/windowutils.h>

#include <QUrl>
#include <QImageReader>
#include <QApplication>
#include <QDesktopWidget>
#include <QtMath>
#include <QPainter>
#include <QVBoxLayout>
#include <QBoxLayout>
#include <QLabel>
#include <QDebug>
#include <QMovie>
#include <QScreen>

using namespace plugin_filepreview;
#define MIN_SIZE QSize(400, 300)

ImageView::ImageView(const QString &fileName, const QByteArray &format, QWidget *parent)
    : QLabel(parent)
{
    setFile(fileName, format);
    setMinimumSize(MIN_SIZE);
    setAlignment(Qt::AlignCenter);
}

void ImageView::setFile(const QString &fileName, const QByteArray &format)
{
    const QSize &dsize = DFMBASE_NAMESPACE::WindowUtils::cursorScreen()->size();

    if (format == QByteArrayLiteral("gif")) {
        if (movie) {
            movie->stop();   // blumia: we need to stop it first before we load a new file
            movie->setFileName(fileName);
        } else {
            movie = new QMovie(fileName, format, this);
        }
        setMovie(movie);
        movie->start();
        sourceImageSize = movie->frameRect().size();
        QSize showSize = QSize(qMin(static_cast<int>(dsize.width() * 0.7), sourceImageSize.width()),
                               qMin(static_cast<int>(dsize.height() * 0.7), sourceImageSize.height()));
        setFixedSize(showSize);
        movie->setScaledSize(showSize);
        return;
    } else {
        setMovie(nullptr);
    }

    if (movie) {
        QMovie *tmpMovie = movie;
        movie = nullptr;
        tmpMovie->stop();
        tmpMovie->disconnect();
        tmpMovie->deleteLater();
        setMinimumSize(MIN_SIZE);
        setMaximumSize(QSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX));
    }

    QImageReader reader(fileName, format);
    sourceImageSize = reader.size();

    // 高效路径：size 探测成功（png/jpeg 等），fromImageReader 直接读入 pixmap，省一次 QImage→QPixmap 转换
    // 回退路径：tga/icns 等插件未实现尺寸探测接口，size() 返回 (-1,-1)，需实际读取以获取真实尺寸
    QPixmap pixmap;
    if (sourceImageSize.isValid()) {
        pixmap = QPixmap::fromImageReader(&reader);
    } else {
        QImage image = reader.read();
        if (image.isNull()) {
            setPixmap(QPixmap());
            return;
        }
        sourceImageSize = image.size();
        pixmap = QPixmap::fromImage(image);
    }

    // 屏幕可用区按 0.7 比例计算显示尺寸，缩放并渲染
    QSize showSize = QSize(qMin(static_cast<int>(dsize.width() * 0.7), sourceImageSize.width()),
                           qMin(static_cast<int>(dsize.height() * 0.7), sourceImageSize.height()));
    setPixmap(pixmap.scaled(showSize, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

QSize ImageView::sourceSize() const
{
    return sourceImageSize;
}
