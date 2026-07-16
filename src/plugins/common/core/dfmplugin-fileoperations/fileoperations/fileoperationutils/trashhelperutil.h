// SPDX-FileCopyrightText: 2025 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TRASHHELPERUTIL_H
#define TRASHHELPERUTIL_H

#include "dfmplugin_fileoperations_global.h"

#include <QMap>
#include <QSharedPointer>
#include <QString>
#include <QUrl>

#include <dfm-io/trashhelper.h>

USING_IO_NAMESPACE
DPFILEOPERATIONS_BEGIN_NAMESPACE

namespace TrashHelperUtil {

// 根据 gio trash 规则，找到源文件被 trash 后所在的 trash 根目录
// 本地文件 -> ~/.local/share/Trash/info
// 外部挂载点文件 -> <mountpoint>/.Trash-<uid>/info
QString findTrashRootDir(const QUrl &sourceUrl);

QMap<QUrl, QUrl> resolveTrashUrls(const QMap<QUrl, QSharedPointer<TrashHelper::DeleteTimeInfo>> &deleteInfos,
                                    const QString &trashDir);

QString getHomeTrashRoot();
}   // namespace TrashHelperUtil
DPFILEOPERATIONS_END_NAMESPACE

#endif   // TRASHHELPERUTIL_H
