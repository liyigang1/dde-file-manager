// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TRASHHELPERUTIL_H
#define TRASHHELPERUTIL_H

#include <dfm-base/dfm_base_global.h>

#include <QMap>
#include <QSharedPointer>
#include <QString>
#include <QUrl>

#include <dfm-io/trashhelper.h>

USING_IO_NAMESPACE
DFMBASE_BEGIN_NAMESPACE

namespace TrashHelperUtil {

// Result of resolving a trash:// URL to physical file path and original path
struct TrashFileResolveResult {
    QUrl fileUrl;       // file:// URL in trash/files
    QString origPath;   // original path from .trashinfo
    qint64 deletionEpoch = 0;
};

// 根据 gio trash 规则，找到源文件被 trash 后所在的 trash 根目录
// 本地文件 -> ~/.local/share/Trash/info
// 外部挂载点文件 -> <mountpoint>/.Trash-<uid>/info
QString findTrashRootDir(const QUrl &sourceUrl);

QMap<QUrl, QUrl> resolveTrashUrls(const QMap<QUrl, QSharedPointer<TrashHelper::DeleteTimeInfo>> &deleteInfos,
                                    const QString &trashDir);

// 从 trash:// URL 找到物理文件和 .trashinfo 中的原始路径
// 先查 home trash，再查各挂载点 trash（跳过不可达挂载点）
TrashFileResolveResult resolveTrashFile(const QUrl &trashUrl);

QString getHomeTrashRoot();
}   // namespace TrashHelperUtil
DFMBASE_END_NAMESPACE

#endif   // TRASHHELPERUTIL_H
