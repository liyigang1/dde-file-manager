// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "trashhelperutil.h"

#include <dfm-base/base/schemefactory.h>
#include <dfm-base/utils/fileutils.h>

#include <QStorageInfo>
#include <QDir>
#include <QDebug>
#include <QRegularExpression>
#include <QDateTime>

#include <dfm-io/dfmio_utils.h>

#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>

DPFILEOPERATIONS_BEGIN_NAMESPACE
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
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;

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

    return !origPath.isEmpty() && deletionEpoch > 0;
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
                trashUrl.setPath(trashFilePath.replace(kHomeTrashFiles, ""));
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

}   // namespace TrashHelperUtil
DPFILEOPERATIONS_END_NAMESPACE
