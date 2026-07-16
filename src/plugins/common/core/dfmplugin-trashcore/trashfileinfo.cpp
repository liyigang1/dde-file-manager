// SPDX-FileCopyrightText: 2022 - 2023 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "private/trashfileinfo_p.h"
#include "utils/trashcorehelper.h"

#include <dfm-base/interfaces/private/fileinfo_p.h>
#include <dfm-base/dfm_global_defines.h>
#include <dfm-base/base/schemefactory.h>
#include <dfm-base/utils/fileutils.h>
#include <dfm-base/file/local/desktopfileinfo.h>
#include <dfm-base/utils/universalutils.h>
#include <dfm-base/base/standardpaths.h>
#include <dfm-base/utils/trashhelperutil.h>

#include <dfm-io/denumerator.h>

#include <QCoreApplication>

DFMBASE_USE_NAMESPACE
namespace dfmplugin_trashcore {

TrashFileInfoPrivate::~TrashFileInfoPrivate()
{
}

void TrashFileInfoPrivate::initTargetAsync(int ioPriority, FileInfo::initQuerierAsyncCallback func, void *userData)
{
    // 1. 读取 target URI（此时 initQuerier 已完成，attribute 可直接读取）
    QVariant attributeTargetUri = dFileInfo->attribute(DFileInfo::AttributeID::kStandardTargetUri);
    if (!attributeTargetUri.toString().isEmpty()) {
        targetUrl = attributeTargetUri.toUrl();
        originalUrl = QUrl::fromUserInput(dFileInfo->attribute(DFileInfo::AttributeID::kTrashOrigPath).toString());
        auto proxy = InfoFactory::create<FileInfo>(targetUrl);
        if (proxy)
            q->setProxy(proxy);
        if (func)
            func(true, userData);
        return;
    }

    if (isTrashRoot) {
        const QUrl &urlTrashFiles = QUrl::fromLocalFile(
            StandardPaths::location(StandardPaths::kTrashLocalFilesPath));
        auto ancestorInfo = QSharedPointer<DFileInfo>::create(urlTrashFiles);
        dAncestorsFileInfo = ancestorInfo;
        if (ancestorInfo.isNull()) {
            if (func)
                func(true, userData);
            return;
        }

        ancestorInfo->initQuerierAsync(ioPriority,
            [this, func, userData, urlTrashFiles](bool ok, void *) {
            // ~/.local/share/Trash/files目录不存在时，这里是本地的这个filesinfo查询失败
            // 但是trash:///查询是成功的，这里还是应该返回成功
            Q_UNUSED(ok);
            targetUrl = urlTrashFiles;
            originalUrl = QUrl();
            auto proxy = InfoFactory::create<FileInfo>(targetUrl);
            if (proxy)
                q->setProxy(proxy);
            if (func)
                func(true, userData);
            }, nullptr);
        return;
    }

    QUrl ancestors = q->fileUrl();
    while (TrashCoreHelper::rootUrl().isParentOf(ancestors)) {
        QUrl urlPre = ancestors;
        ancestors = UrlRoute::urlParent(ancestors);
        if (UniversalUtils::urlEquals(TrashCoreHelper::rootUrl(), ancestors)) {
            ancestors = urlPre;
            break;
        }
    }

    QSharedPointer<DFileInfo> fileinfo { new DFileInfo(ancestors) };
    fileinfo->initQuerierAsync(ioPriority,  [this, func, userData, fileinfo](bool ok, void *) {
        if (ok) {
            bool successed = false;
            const QUrl &ancestorsTargetUrl = fileinfo->attribute(DFileInfo::AttributeID::kStandardTargetUri).toUrl();
            if (ancestorsTargetUrl.isValid()) {
                QString localRootPath = ancestorsTargetUrl.toString();
                const QString &fileSuffix = q->fileUrl().path().mid(q->fileUrl().path().indexOf("/", 1));
                const QUrl &urlReal = localRootPath + fileSuffix;

                targetUrl = urlReal;
                QString localRootOriginalPath = fileinfo->attribute(DFileInfo::AttributeID::kTrashOrigPath).toString();
                originalUrl = QUrl::fromUserInput(localRootOriginalPath + fileSuffix);
                dAncestorsFileInfo = fileinfo;
                successed = true;
            }
            if (func)
                func(successed, userData);
        } else {
            if (func)
                func(false, userData);
        }
    }, nullptr);
}

QUrl TrashFileInfoPrivate::initTarget()
{
    QVariant attributeTargetUri = dFileInfo->attribute(DFileInfo::AttributeID::kStandardTargetUri);
    if (!attributeTargetUri.toString().isEmpty())
        targetUrl = dFileInfo->attribute(DFileInfo::AttributeID::kStandardTargetUri).toUrl();

    originalUrl = QUrl::fromUserInput(dFileInfo->attribute(DFileInfo::AttributeID::kTrashOrigPath).toString());
    if (!targetUrl.isValid() && !isTrashRoot) {
        QUrl ancestors = q->fileUrl();
        while (TrashCoreHelper::rootUrl().isParentOf(ancestors)) {
            QUrl urlPre = ancestors;
            ancestors = UrlRoute::urlParent(ancestors);
            if (UniversalUtils::urlEquals(TrashCoreHelper::rootUrl(), ancestors)) {
                ancestors = urlPre;
                break;
            }
        }

        QSharedPointer<DFileInfo> fileinfo { new DFileInfo(ancestors) };
        if (fileinfo->initQuerier()) {
            const QUrl &ancestorsTargetUrl = fileinfo->attribute(DFileInfo::AttributeID::kStandardTargetUri).toUrl();
            if (ancestorsTargetUrl.isValid()) {
                QString localRootPath = ancestorsTargetUrl.toString();
                const QString &fileSuffix = q->fileUrl().path().mid(q->fileUrl().path().indexOf("/", 1));
                const QUrl &urlReal = localRootPath + fileSuffix;

                targetUrl = urlReal;
                QString localRootOriginalPath = fileinfo->attribute(DFileInfo::AttributeID::kTrashOrigPath).toString();
                originalUrl = QUrl::fromUserInput(localRootOriginalPath + fileSuffix);
                dAncestorsFileInfo = fileinfo;
                return urlReal;
            }
        }
    } else if (isTrashRoot) {
        return initTrashRootInfo();
    }

    return targetUrl;
}

QString TrashFileInfoPrivate::fileName() const
{
    if (!dFileInfo)
        return QString();

    return dFileInfo->attribute(DFileInfo::AttributeID::kStandardName).toString();
}

QString TrashFileInfoPrivate::copyName() const
{
    if (!dFileInfo)
        return QString();

    if (targetUrl.isValid()) {
        if (FileUtils::isDesktopFile(targetUrl)) {
            DesktopFileInfo dfi(targetUrl);
            return dfi.nameOf(NameInfoType::kFileCopyName);
        }
    }

    return dFileInfo->attribute(DFileInfo::AttributeID::kStandardCopyName).toString();
}

QString TrashFileInfoPrivate::mimeTypeName()
{
    if (!dFileInfo)
        return QString();

    QString type;
    bool success = false;
    type = dFileInfo->attribute(DFileInfo::AttributeID::kStandardContentType, &success).toString();
    return type;
}

QDateTime TrashFileInfoPrivate::lastRead() const
{
    if (!dFileInfo)
        return QDateTime();

    QDateTime time;
    bool success = false;
    if (isTrashRoot) {
        if (dAncestorsFileInfo)
            time = QDateTime::fromTime_t(static_cast<uint>(dAncestorsFileInfo->attribute(DFileInfo::AttributeID::kTimeAccess, &success).value<uint64_t>()));
        return time;
    }

    uint64_t data = dFileInfo->attribute(DFileInfo::AttributeID::kTimeAccess, &success).value<uint64_t>();
    if (success) {
        time = QDateTime::fromTime_t(static_cast<uint>(data));
    } else {
        if (dAncestorsFileInfo)
            time = QDateTime::fromTime_t(static_cast<uint>(dAncestorsFileInfo->attribute(DFileInfo::AttributeID::kTimeAccess, &success).value<uint64_t>()));
    }
    return time;
}

QDateTime TrashFileInfoPrivate::lastModified() const
{
    if (!dFileInfo)
        return QDateTime();

    QDateTime time;
    bool success = false;
    if (isTrashRoot) {
        if (dAncestorsFileInfo)
            time = QDateTime::fromTime_t(static_cast<uint>(dAncestorsFileInfo->attribute(DFileInfo::AttributeID::kTimeModified, &success).value<uint64_t>()));
        return time;
    }

    uint64_t data = dFileInfo->attribute(DFileInfo::AttributeID::kTimeModified, &success).value<uint64_t>();
    if (success) {
        time = QDateTime::fromTime_t(static_cast<uint>(data));
    } else {
        if (dAncestorsFileInfo)
            time = QDateTime::fromTime_t(static_cast<uint>(dAncestorsFileInfo->attribute(DFileInfo::AttributeID::kTimeModified, &success).value<uint64_t>()));
    }
    return time;
}

QDateTime TrashFileInfoPrivate::deletionTime() const
{
    if (isTrashRoot) {
        if (dAncestorsFileInfo)
            return QDateTime::fromString(dAncestorsFileInfo->attribute(DFileInfo::AttributeID::kTrashDeletionDate).toString(), Qt::ISODate);
        return QDateTime();
    }

    if (deletionEpoch > 0)
        return QDateTime::fromSecsSinceEpoch(deletionEpoch.load());

    // 如果 initOriginalUrl 成功但 deletion 为 0，说明 DeletionDate 缺失
    // 此时 dFileInfo 未通过 initQuerier() 初始化，直接返回无效时间
    if (targetUrl.isValid())
        return QDateTime();

    if (!dFileInfo)
        return QDateTime();

    return QDateTime::fromString(dFileInfo->attribute(DFileInfo::AttributeID::kTrashDeletionDate).toString(), Qt::ISODate);
}

bool TrashFileInfoPrivate::initOriginalUrl()
{
    if (!dFileInfo)
        return false;

    auto trashurl = dFileInfo->uri();
    if (isTrashRoot)
        return initTrashRootInfo().isValid();

    if (trashurl.scheme() != "trash")
        return false;

    auto result = TrashHelperUtil::resolveTrashFile(trashurl);
    if (!result.fileUrl.isValid())
        return false;
    targetUrl = result.fileUrl;
    originalUrl = QUrl::fromLocalFile(result.origPath);
    deletionEpoch = result.deletionEpoch;
    auto proxy = InfoFactory::create<FileInfo>(targetUrl);
    if (proxy)
        q->setProxy(proxy);
    return true;
}

QUrl TrashFileInfoPrivate::initTrashRootInfo()
{
    const QUrl &urlTrashFiles = QUrl::fromLocalFile(StandardPaths::location(StandardPaths::kTrashLocalFilesPath));
    QSharedPointer<DFileInfo> fileinfo { new DFileInfo(urlTrashFiles) };
    if (fileinfo->initQuerier()) {
        targetUrl = urlTrashFiles;
        originalUrl = QUrl();
        dAncestorsFileInfo = fileinfo;
        return targetUrl;
    }
    return targetUrl;
}

TrashFileInfo::TrashFileInfo(const QUrl &url)
    : ProxyFileInfo(url), d(new TrashFileInfoPrivate(this))
{
    d->dFileInfo.reset(new DFileInfo(url));
    d->isTrashRoot = FileUtils::isTrashRootFile(url);
    if (!d->initOriginalUrl())
        initQuerier();
}

TrashFileInfo::TrashFileInfo()
    : ProxyFileInfo(FileUtils::trashRootUrl()), d(new TrashFileInfoPrivate(this))
{
    d->isTrashRoot = true;
    d->dFileInfo.reset(new DFileInfo(url));
    if (!d->initOriginalUrl())
        initQuerier();
}

TrashFileInfo::~TrashFileInfo()
{
}

bool TrashFileInfo::initQuerier()
{
    if (!d->dFileInfo)
        return false;

    bool init = d->dFileInfo->initQuerier();
    if (!init)
        return false;

    const QUrl &urlTarget = d->initTarget();
    if (urlTarget.isValid()) {
        d->targetUrl.setPath(urlTarget.path());
        auto proxy = InfoFactory::create<FileInfo>(d->targetUrl);
        if (proxy)
            setProxy(proxy);
    } else {
        if (!d->isTrashRoot)
            fmWarning() << "create proxy failed, target url is invalid, url: " << url;
        return false;

    }
    return true;
}

void TrashFileInfo::initQuerierAsync(int ioPriority, FileInfo::initQuerierAsyncCallback func, void *userData)
{
    if (!d->dFileInfo) {
        if (func) func(false, userData);
        return;
    }

    d->dFileInfo->initQuerierAsync(ioPriority,
        [this, func, userData, ioPriority](bool ok, void *) {
            if (!ok) {
                if (func) func(false, userData);
                return;
            }
            d->initTargetAsync(ioPriority, func, userData);
        }, nullptr);
}

bool TrashFileInfo::exists() const
{
    if (d->isTrashRoot)
        return true;

    if (d->targetUrl.isValid())
        return ProxyFileInfo::exists();

    if (d->dFileInfo)
        return d->dFileInfo->exists();

    return ProxyFileInfo::exists();
}

Qt::DropActions TrashFileInfo::supportedOfAttributes(const FileInfo::SupportType type) const
{
    switch (type) {
    case FileInfo::SupportType::kDrop: {
        const QString &path = url.path();

        return path.isEmpty() || path == "/" ? Qt::MoveAction : Qt::IgnoreAction;
    }
    case FileInfo::SupportType::kDrag:
        return Qt::CopyAction | Qt::MoveAction;
    default:
        return ProxyFileInfo::supportedOfAttributes(type);
    }
}

void TrashFileInfo::refresh()
{
    ProxyFileInfo::refresh();
}

QString TrashFileInfo::nameOf(const NameInfoType type) const
{
    switch (type) {
    case NameInfoType::kFileName:
        return d->fileName();
    case NameInfoType::kFileCopyName: {
        if (d->targetUrl.isValid()) {
            if (FileUtils::isDesktopFile(d->targetUrl)) {
                return d->copyName();
            }
        }
        return displayOf(DisPlayInfoType::kFileDisplayName);
    }
    case NameInfoType::kMimeTypeName:
        if (d->targetUrl.isValid())
            return ProxyFileInfo::nameOf(type);

        return d->mimeTypeName();
    default:
        return ProxyFileInfo::nameOf(type);
    }
}

QString TrashFileInfo::displayOf(const DisPlayInfoType type) const
{
    if (DisPlayInfoType::kFileDisplayName == type) {
        if (urlOf(UrlInfoType::kUrl) == TrashCoreHelper::rootUrl())
            return QCoreApplication::translate("PathManager", "Trash");

        if (!d->dFileInfo)
            return QString();

        if (d->targetUrl.isValid()) {
            if (FileUtils::isDesktopFileSuffix(d->targetUrl)) {
                DesktopFileInfo dfi(d->targetUrl);
                return dfi.displayOf(DisPlayInfoType::kFileDisplayName);
            }
        }

        if (d->originalUrl.isValid())
            return d->originalUrl.fileName();

        return d->dFileInfo->attribute(DFileInfo::AttributeID::kStandardDisplayName).toString();
    }

    return ProxyFileInfo::displayOf(type);
}
QString TrashFileInfo::pathOf(const PathInfoType type) const
{
    switch (type) {
    case FilePathInfoType::kSymLinkTarget:
        return d->symLinkTarget();
    default:
        return ProxyFileInfo::pathOf(type);
    }
}

QUrl TrashFileInfo::urlOf(const UrlInfoType type) const
{
    switch (type) {
    case FileUrlInfoType::kRedirectedFileUrl:
        return d->targetUrl;
    case FileUrlInfoType::kOriginalUrl:
        return d->originalUrl;
    case FileUrlInfoType::kUrl:
        return url;
    default:
        return ProxyFileInfo::urlOf(type);
    }
}

bool TrashFileInfo::canAttributes(const CanableInfoType type) const
{
    switch (type) {
    case FileCanType::kCanDelete:
        if (!d->dFileInfo || d->isTrashRoot)
            return false;

        if (d->targetUrl.isValid())
            return ProxyFileInfo::canAttributes(type);

        return d->dFileInfo->attribute(DFileInfo::AttributeID::kAccessCanDelete, nullptr).toBool();
    case FileCanType::kCanTrash:
        return false;
    case FileCanType::kCanRename:
        return false;
    case FileCanType::kCanDrop:
        return d->isTrashRoot;
    case FileCanType::kCanHidden:
        return false;
    case FileCanType::kCanRedirectionFileUrl:
        return true;
    default:
        return ProxyFileInfo::canAttributes(type);
    }
}

QFile::Permissions TrashFileInfo::permissions() const
{
    QFileDevice::Permissions ps;

    if (!d->isTrashRoot && d->targetUrl.isValid())
        return ProxyFileInfo::permissions();

    if (d->dFileInfo) {
        ps = static_cast<QFileDevice::Permissions>(static_cast<uint16_t>(d->dFileInfo->permissions()));
    }

    ps &= ~QFileDevice::WriteOwner;
    ps &= ~QFileDevice::WriteUser;
    ps &= ~QFileDevice::WriteGroup;
    ps &= ~QFileDevice::WriteOther;

    return ps;
}

QIcon TrashFileInfo::fileIcon()
{
    if (d->targetUrl.isValid()) {
        if (FileUtils::isDesktopFileSuffix(d->targetUrl)) {
            DesktopFileInfo dfi(d->targetUrl);
            return dfi.fileIcon();
        }
    }

    return ProxyFileInfo::fileIcon();
}

qint64 TrashFileInfo::size() const
{
    if (!d->dFileInfo)
        return qint64();

    if (d->isTrashRoot) {
        auto data = TrashCoreHelper::calculateTrashRoot();
        return data.first;
    }

    return ProxyFileInfo::size();
}

QString TrashFileInfoPrivate::symLinkTarget() const
{
    if (!dFileInfo)
        return QString();

    QString symLinkTarget;
    bool success = false;
    symLinkTarget = dFileInfo->attribute(DFileInfo::AttributeID::kStandardSymlinkTarget, &success).toString();
    return symLinkTarget;
}

int TrashFileInfo::countChildFile() const
{
    if (d->isTrashRoot) {
        if (!d->dFileInfo)
            return 0;

        return d->dFileInfo->attribute(DFMIO::DFileInfo::AttributeID::kTrashItemCount).toInt();
    }

    if (isAttributes(OptInfoType::kIsDir)) {
        DFMIO::DEnumerator enumerator(urlOf(UrlInfoType::kUrl));
        return int(enumerator.fileCount());
    }

    return -1;
}

bool TrashFileInfo::isAttributes(const OptInfoType type) const
{
    switch (type) {
    case FileIsType::kIsDir:
        if (d->isTrashRoot)
            return true;
        return ProxyFileInfo::isAttributes(type);
    case FileIsType::kIsReadable:
        if (d->isTrashRoot)
            return true;

        if (d->targetUrl.isValid())
            return ProxyFileInfo::isAttributes(OptInfoType::kIsReadable);

        if (!d->dFileInfo)
            return false;

        return d->dFileInfo->attribute(DFileInfo::AttributeID::kAccessCanRead, nullptr).toBool();
    case FileIsType::kIsWritable:
        if (d->isTrashRoot)
            return true;

        if (d->targetUrl.isValid())
            return ProxyFileInfo::isAttributes(type);

        if (!d->dFileInfo)
            return false;

        return d->dFileInfo->attribute(DFileInfo::AttributeID::kAccessCanWrite, nullptr).toBool();
    case FileIsType::kIsHidden:
        return false;
    case FileIsType::kIsSymLink:
        if (d->isTrashRoot)
            return false;

        if (d->targetUrl.isValid())
            return ProxyFileInfo::isAttributes(type);

        if (!d->dFileInfo)
            return false;

        return d->dFileInfo->attribute(DFileInfo::AttributeID::kStandardIsSymlink, nullptr).toBool();
    default:
        return ProxyFileInfo::isAttributes(type);
    }
}

QVariant TrashFileInfo::timeOf(const TimeInfoType type) const
{
    switch (type) {
    case TimeInfoType::kLastRead:
        if (!d->isTrashRoot && d->targetUrl.isValid())
            return ProxyFileInfo::timeOf(type);
        return d->lastRead();
    case TimeInfoType::kLastModified:
        if (!d->isTrashRoot && d->targetUrl.isValid())
            return ProxyFileInfo::timeOf(type);
        return d->lastModified();
    case TimeInfoType::kDeletionTime:
        return d->deletionTime();
    default:
        return ProxyFileInfo::timeOf(type);
    }
}

QVariant TrashFileInfo::customData(int role) const
{
    using namespace dfmbase::Global;
    if (role == kItemFileOriginalPath)
        return urlOf(UrlInfoType::kOriginalUrl).path();
    else if (role == kItemFileDeletionDate)
        return d->deletionTime().toString(FileUtils::dateTimeFormat());
    else if (role == Global::ItemRoles::kItemFileRefreshIcon){
        return ProxyFileInfo::customData(role);
    }
    else
        return QVariant();
}

}
