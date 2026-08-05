// SPDX-FileCopyrightText: 2022 - 2023 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "textpreview.h"
#include "dfileservices.h"
#include "textbrowseredit.h"
#include "textcontextwidget.h"

#include <dfm-base/interfaces/fileinfo.h>

#include <DTextEncoding>

#include <QProcess>
#include <QUrl>
#include <QFileInfo>
#include <QDebug>

using namespace std;
DFMBASE_USE_NAMESPACE
using namespace plugin_filepreview;
static constexpr int kReadTextSize { 1024 * 1024 * 5 };

TextPreview::TextPreview(QObject *parent)
    : AbstractBasePreview(parent)
{
}

TextPreview::~TextPreview()
{
    if (textBrowser)
        textBrowser->deleteLater();
}

bool TextPreview::setFileUrl(const QUrl &url)
{
    if (selectUrl == url)
        return true;

    selectUrl = url;

    device.open(url.path().toLocal8Bit().data(), ios::binary);

    if (!device.is_open()) {
        fmWarning() << "Text Preview: File open failed!";
        return false;
    }

    if (!textBrowser) {
        textBrowser = new TextContextWidget;
    }

    titleStr = QFileInfo(url.toLocalFile()).fileName();

    long len = device.seekg(0, ios::end).tellg();
    if (len <= 0)
        return false;

    if (len > kReadTextSize)
        len = kReadTextSize;

    char *buf = new char[static_cast<unsigned long>(len)];
    device.seekg(0, ios::beg).read(buf, static_cast<streamsize>(len));
    device.close();
    // 拒绝将 ZIP 容器格式的压缩归档(如 XPS/OXPS)当作纯文本预览
    // 这类文件被误判为 text/* 时直接读取压缩二进制会显示乱码
    if (len >= 4
        && static_cast<unsigned char>(buf[0]) == 0x50
        && static_cast<unsigned char>(buf[1]) == 0x4B
        && static_cast<unsigned char>(buf[2]) == 0x03
        && static_cast<unsigned char>(buf[3]) == 0x04) {
        fmInfo() << "Text Preview: skip zip-based archive, not plain text:" << url;
        delete[] buf;
        buf = nullptr;
        return false;
    }
    bool ok {false};
    QString fileec = DTK_NAMESPACE::DCORE_NAMESPACE::DTextEncoding::detectFileEncoding(url.path(), &ok);
    std::string strBuf(buf, static_cast<unsigned long>(len));
    if (ok && fileec.toLower() != "utf-8") {
        QByteArray out;
        QByteArray in(buf, static_cast<int>(len));
        if (DTK_NAMESPACE::DCORE_NAMESPACE::DTextEncoding::convertTextEncoding(in, out, "utf-8"))
            strBuf = out.toStdString();
    }
    textBrowser->textBrowserEdit()->setFileData(strBuf);
    delete[] buf;
    buf = nullptr;

    Q_EMIT titleChanged();

    return true;
}

QUrl TextPreview::fileUrl() const
{
    return selectUrl;
}

QWidget *TextPreview::contentWidget() const
{
    return textBrowser;
}

QString TextPreview::title() const
{
    return titleStr;
}

bool TextPreview::showStatusBarSeparator() const
{
    return false;
}
