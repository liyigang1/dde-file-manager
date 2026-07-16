// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "trashhelperutil.h"

#include <dfm-base/base/schemefactory.h>
#include <dfm-base/utils/fileutils.h>

#include <QStorageInfo>
#include <QDir>
#include <QFile>
#include <QDebug>
#include <QRegularExpression>
#include <QDateTime>
#include <QTextStream>

#include <dfm-io/dfmio_utils.h>

#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>

DFMBASE_BEGIN_NAMESPACE
namespace {

static const QRegularExpression kConflictSuffixRe(QStringLiteral("^(\\d+)\\.(.+)$"));
static const QRegularExpression kConflictSuffixRe2(QStringLiteral("^(\\d+)$"));

static QString stripTrashInfoSuffix(const QString &infoFileName)
{
    if (infoFileName.endsWith(".trashinfo"))
        return infoFileName.left(infoFileName.length() - 10);
    return infoFileName;
}

// gio trash conflict naming: insert ".N" before the first "." in basename
// e.g. "新建文本.txt" -> "新建文本.2.txt"
static QString stripConflictSuffix(const QString &fileName)
{
    int firstDot = fileName.indexOf('.');
    if (firstDot < 0)
        return fileName;

    QString afterFirstDot = fileName.mid(firstDot + 1);
    auto match = kConflictSuffixRe.match(afterFirstDot);
    if (match.hasMatch()) {
        bool ok = false;
        int num = match.captured(1).toInt(&ok);
        if (ok && num >= 2)
            return fileName.left(firstDot) + "." + match.captured(2);
    }

    auto match2 = kConflictSuffixRe2.match(afterFirstDot);
    if (match2.hasMatch()) {
        bool ok = false;
        int num = match2.captured(1).toInt(&ok);
        if (ok && num >= 2)
            return fileName.left(firstDot);
    }

    return fileName;
}

// parse .trashinfo file, return true if Path and DeletionDate found
static bool parseTrashInfo(const QString &infoFilePath, QString &origPath, qint64 &deletionEpoch)
{
    QFile f(infoFilePath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning() << "parseTrashInfo: cannot open" << infoFilePath << f.errorString();
        return false;
    }

    QTextStream stream(&f);
    origPath.clear();
    deletionEpoch = 0;

    while (!stream.atEnd()) {
        QString line = stream.readLine();
        if (line.startsWith("Path=")) {
            origPath = line.mid(5);
        } else if (line.startsWith("DeletionDate=")) {
            QString dateStr = line.mid(13);
            QDateTime dt = QDateTime::fromString(dateStr, Qt::ISODate);
            if (dt.isValid())
                deletionEpoch = dt.toSecsSinceEpoch();
        }
    }

    // 仅需 Path= 有效即返回 true，DeletionDate 可选
    return !origPath.isEmpty();
}

}   // namespace

namespace TrashHelperUtil {

static const QString kHomeTrash = QDir::homePath() + "/.local/share/Trash";
static const QString kHomeTrashFiles = QDir::homePath() + "/.local/share/Trash/files";

QString findTrashRootDir(const QUrl &sourceUrl)
{
    QString rootPath = DFMUtils::mountPathFromUrl(dfmbase::FileUtils::bindUrlTransform(sourceUrl));

    if (rootPath == "/home" || rootPath == "/" || rootPath.isEmpty()) {
        return kHomeTrash;
    }

    uid_t uid = getuid();
    return rootPath + "/.Trash-" + QString::number(uid);
}

QMap<QUrl, QUrl> resolveTrashUrls(const QMap<QUrl, QSharedPointer<TrashHelper::DeleteTimeInfo>> &deleteInfos,
                                    const QString &trashDir)
{
    QMap<QUrl, QUrl> result;

    if (deleteInfos.isEmpty() || trashDir.isEmpty())
        return result;

    QString infoDir = trashDir + "/info";
    QString filesDir = trashDir + "/files/";
    bool isHomeDir = trashDir == kHomeTrash;
    QString mountRoot = trashDir.left(trashDir.lastIndexOf("/.Trash-"));
    QByteArray infoDirPath = infoDir.toUtf8();
    DIR *dir = opendir(infoDirPath.constData());
    if (!dir) {
        qWarning() << "resolveTrashUrls: opendir failed for" << infoDir << strerror(errno);
        return result;
    }

    struct dirent *entry = nullptr;
    while ((entry = readdir(dir)) != nullptr) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
            continue;

        QString infoFileName = QString::fromUtf8(entry->d_name);
        if (!infoFileName.endsWith(".trashinfo"))
            continue;

        // strip ".trashinfo" -> "新建文本.2.txt", then strip conflict ".N" -> "新建文本.txt"
        QString baseName = stripConflictSuffix(stripTrashInfoSuffix(infoFileName));

        auto mapIt = deleteInfos.constBegin();
        bool matched = false;
        for (; mapIt != deleteInfos.constEnd(); ++mapIt) {
            if (result.contains(mapIt.key()))
                continue;

            if (mapIt.key().fileName() != baseName)
                continue;

            // read .trashinfo content
            QString infoFilePath = infoDir + "/" + infoFileName;
            QString origPath;
            qint64 deletionEpoch = 0;
            if (!parseTrashInfo(infoFilePath, origPath, deletionEpoch))
                continue;

            // decode percent-encoded origPath and compare with source file path
            QString decodedOrigPath = QUrl::fromPercentEncoding(origPath.toUtf8());
            QString sourcePath = mapIt.key().toLocalFile();
            if (isHomeDir) {
                // home trash: .trashinfo 存储绝对路径，直接比较
                if (decodedOrigPath != sourcePath)
                    continue;
            } else {
                // 外部挂载 trash: .trashinfo 存储相对于挂载点的路径
                // 需要将源文件路径转换为相对于挂载点的路径后比较
                QString relativePath = sourcePath;
                if (sourcePath.startsWith(mountRoot + "/"))
                    relativePath = sourcePath.mid(mountRoot.length()); // 保留前导 /
                if (decodedOrigPath != relativePath)
                    continue;
            }

            // match deletion time window
            const auto &deleteTimeInfo = mapIt.value();
            if (deletionEpoch >= deleteTimeInfo->startTime && deletionEpoch <= deleteTimeInfo->endTime) {
                // construct trash file path: trashDir + "/files/" + infoFileName minus ".trashinfo"
                QString filesName = stripTrashInfoSuffix(infoFileName);
                QString trashFilePath = filesDir + filesName;
                QUrl trashUrl;
                trashUrl.setScheme("trash");
                // 只有主目录下的trash使用的是相对路径，其他都是使用的绝对路径所以这里进行了替换
                if (trashFilePath.startsWith(kHomeTrashFiles))
                    trashFilePath = trashFilePath.mid(kHomeTrashFiles.length());
                trashUrl.setPath(trashFilePath);
                result.insert(mapIt.key(), trashUrl);
                matched = true;
                break;
            }
        }

        if (matched && result.size() == deleteInfos.size())
            break;
    }

    closedir(dir);

    return result;
}

QString getHomeTrashRoot()
{
    return kHomeTrash;
}

TrashFileResolveResult resolveTrashFile(const QUrl &trashUrl)
{
    TrashFileResolveResult result;

    if (trashUrl.scheme() != Global::Scheme::kTrash)
        return result;

    // Extract filename from trash:// URL (path is "/filename")
    // 主目录trash: url : trash:///text.txt
    // 非主目录trash: url : trash:///\media\user\mydata\.Trash-1000\files\text.txt
    QString fileName = QUrl::fromPercentEncoding(trashUrl.path().toUtf8());
    fileName = QDir::cleanPath(fileName);
    QString rootPath;
    if (fileName.startsWith("/"))
        fileName = fileName.mid(1);
    if (fileName.isEmpty())
        return result;

    auto tryResolve = [&](const QString &trashRoot) -> bool {
        QString filePath = trashRoot + "/files/" + fileName;

        // Read .trashinfo to get origPath
        QString origPath;
        qint64 deletionEpoch = 0;
        QString infoFilePath = trashRoot + "/info/" + fileName + ".trashinfo";
        // 主目录trash: info 内容:
        // [Trash Info]
        // Path=/home/user/Pictures/memory-limit.conf
        // DeletionDate=2026-07-15T15:49:24
        // 非主目录trash: info 内容:

        // [Trash Info]
        // Path=%E6%96%B0%E5%BB%BA%E6%96%87%E6%9C%AC.txt
        // DeletionDate=2026-07-16T11:30:19
        // 所以需要rootpath拼接
        if (parseTrashInfo(infoFilePath, origPath, deletionEpoch)) {
            // rootPath 已是明文，无需解码
            result.fileUrl = QUrl::fromLocalFile(filePath);
            result.origPath = QDir::cleanPath(rootPath + QUrl::fromPercentEncoding(origPath.toUtf8()));
            result.deletionEpoch = deletionEpoch;
            return true;   // <-- 添加此行：parseTrashInfo 成功时返回 true
        }
        return false;
    };

    auto otherTrashFlag = "\\.Trash-" + QString::number(getuid()) + "\\files\\";
    // 1. Home trash (always local, never blocks on SMB disconnect)
    if (!fileName.contains(otherTrashFlag)) {
        tryResolve(kHomeTrash);
        return result;
    }

    fileName = fileName.replace("\\", "/");
    QString trashRootPath = fileName.left(fileName.lastIndexOf("/"));
    if (fileName.startsWith(trashRootPath + "/"))
        fileName = fileName.mid(trashRootPath.length() + 1);

    if (!trashRootPath.endsWith("/files") || !trashRootPath.contains(".Trash-") || fileName.isEmpty())
        return result;

    trashRootPath = trashRootPath.left(trashRootPath.length() - 6);
    rootPath = trashRootPath.left(trashRootPath.lastIndexOf(".Trash-"));

    tryResolve(trashRootPath);

    return result;
}

}   // namespace TrashHelperUtil
DFMBASE_END_NAMESPACE
