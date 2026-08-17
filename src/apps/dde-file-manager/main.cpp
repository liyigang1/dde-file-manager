// SPDX-FileCopyrightText: 2020 - 2023 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "config.h"   //cmake
#include "singleapplication.h"
#include "commandparser.h"
#include "safemode.h"

#include "tools/upgrade/builtininterface.h"

#include <dfm-base/dfm_plugin_defines.h>
#include <dfm-base/utils/sysinfoutils.h>
#include <dfm-base/utils/loggerrules.h>
#include <dfm-base/utils/signalhandler.h>
#include <dfm-base/base/configs/dconfig/dconfigmanager.h>

#include <dfm-framework/dpf.h>
#include <dfm-framework/backtrace/backtrace.h>

#include <DApplicationSettings>
#include <DSysInfo>

#include <QIcon>
#include <QDir>
#include <QTextCodec>
#include <QProcess>
#include <QTimer>

#include <csignal>
#include <cstdio>
#include <cstring>
#include <limits.h>
#include <malloc.h>
#include <sys/types.h>
#include <unistd.h>

Q_LOGGING_CATEGORY(logAppFileManager, "org.deepin.dde.filemanager.filemanager")

DGUI_USE_NAMESPACE
DWIDGET_USE_NAMESPACE
DCORE_USE_NAMESPACE
DFMBASE_USE_NAMESPACE

#ifdef DFM_ORGANIZATION_NAME
#    define ORGANIZATION_NAME DFM_ORGANIZATION_NAME
#else
#    define ORGANIZATION_NAME "deepin"
#endif

#define BUILD_VERSION ((QString(VERSION) == "") ? "6.0.0.0" : QString(VERSION))

// defualt plugin IID
static constexpr char kFmPluginInterface[] { "org.deepin.plugin.filemanager" };
static constexpr char kCommonPluginInterface[] { "org.deepin.plugin.common" };
static constexpr char kPluginCore[] { "dfmplugin-core" };
static constexpr char kLibCore[] { "libdfmplugin-core.so" };

static constexpr int kMemoryThreshold { 80 * 1024 };   // 80MB
static constexpr int kTimerInterval { 60 * 1000 };   // 1 min
static bool sigtermReceived { false };

static QTimer timer;

/* Within an SSH session, I can use gvfs-mount provided that
 * dbus-daemon is launched first and the environment variable DBUS_SESSION_BUS_ADDRESS is set.
 *
 * gvfs-mount and other GVFS utilities must all talk to the same D-Bus session. Hence,
 * if you use multiple SSH sessions or otherwise use mounts across login sessions, you must:
 * - start D-Bus the first time it is needed, at the latest;
 * - take care not to let D-Bus end with the session, as long as there are mounted GVFS filesystems;
 * - reuse the existing D-Bus session at login time if there is one.
 * see https://unix.stackexchange.com/questions/44317/reuse-d-bus-sessions-across-login-sessions for that.
 */
static void setEnvForRoot()
{
    QFile machineId("/var/lib/dbus/machine-id");
    if (!machineId.open(QIODevice::ReadOnly)) {
        qCWarning(logAppFileManager) << "Failed to open machine-id file";
        return;
    }

    QString id = QString::fromUtf8(machineId.readAll()).trimmed();
    machineId.close();

    QProcess p;
    p.start("dbus-launch", QStringList() << "--autolaunch" << id);
    p.waitForFinished();
    QString envName("DBUS_SESSION_BUS_ADDRESS");
    QString output(p.readAllStandardOutput());
    QStringList group(output.split(" "));
    for (const QString &vals : group) {
        const QStringList &envGroup = vals.split(",");
        for (const QString &env : envGroup) {
            int mid = env.indexOf("=");
            if (env.startsWith(envName) && mid >= envName.size()) {
                QString v(env.mid(mid + 1));
                QByteArray nameBytes(envName.toLocal8Bit());
                QByteArray vBytes(v.toLocal8Bit());
                int ret = setenv(nameBytes.data(), vBytes.data(), 1);
                qCDebug(logAppFileManager) << "set " << env << "=" << v << "ret=" << ret;
                return;
            }
        }
    }
}

static bool lazyLoadFilter(const QString &name)
{
    static const auto &kAllNames {
        DFMBASE_NAMESPACE::Plugins::Utils::filemanagerCorePlugins()
    };

    if (!kAllNames.contains(name))
        return true;
    return false;
}

static QStringList buildBlackNames()
{
    QStringList blackNames { DConfigManager::instance()->value(kPluginsDConfName, "filemanager.blackList").toStringList() };
    const QStringList &disableNames { DConfigManager::instance()->value(kPluginsDConfName, "filemanager.disablelist").toStringList() };
#ifndef ENABLE_SMB_IN_ADMIN
    /*
     * NOTE(xust): the secret manager cannot be launched in WAYLAND ADMIN mode,
     * which cause file-manager freeze when mount samba (dfm-mount using secret-manager
     * to save/get the password of samba by sync).
     * and the Admin mode is designed for operate files those normal user cannot write
     * and should be the smallest dfm, so remove the smb-browser plugin in Admin mode
     * */
    if (SysInfoUtils::isOpenAsAdmin() && !blackNames.contains("dfmplugin-smbbrowser"))
        blackNames << "dfmplugin-smbbrowser";
#endif

    // Bluetooth plugin initializes a synchronous DBus interface to com.deepin.daemon.Bluetooth
    // on the main thread. In admin mode the process runs on a fresh empty session bus (via pkexec
    // dbus-launch) where the bluetooth daemon cannot be activated, causing a ~25s DBus activation
    // timeout that freezes the window. Admin mode is the minimal dfm, so blacklist bluetooth.
    if (SysInfoUtils::isOpenAsAdmin() && !blackNames.contains("dfmplugin-bluetooth"))
        blackNames << "dfmplugin-bluetooth";

    std::copy_if(disableNames.begin(), disableNames.end(), std::back_inserter(blackNames), [blackNames](const QString &name) {
        return !blackNames.contains(name);
    });
    qCDebug(logAppFileManager) << "build all blacknames:" << blackNames;
    return blackNames;
}

static bool pluginsLoad()
{
    QString msg;
    if (!DConfigManager::instance()->addConfig(kPluginsDConfName, &msg))
        qCWarning(logAppFileManager) << "Load plugins but dconfig failed: " << msg;

    QStringList pluginsDirs;
#ifdef QT_DEBUG
    const QString &pluginsDir { DFM_BUILD_PLUGIN_DIR };
    qCInfo(logAppFileManager) << QString("Load plugins path : %1").arg(pluginsDir);
    pluginsDirs.push_back(pluginsDir + "/filemanager");
    pluginsDirs.push_back(pluginsDir + "/common");
    pluginsDirs.push_back(pluginsDir);
#else
    pluginsDirs << QString(DFM_PLUGIN_COMMON_CORE_DIR)
                << QString(DFM_PLUGIN_FILEMANAGER_CORE_DIR)
                << QString(DFM_PLUGIN_COMMON_EDGE_DIR)
                << QString(DFM_PLUGIN_FILEMANAGER_EDGE_DIR);
#endif

    qCInfo(logAppFileManager) << "Using plugins dir:" << pluginsDirs;

    bool enableHeadless { DConfigManager::instance()->value(kDefaultCfgPath, "dfm.headless", false).toBool() };

    // headless 守护进程模式不弹通知，但仍需拉黑过滤
    if (enableHeadless && CommandParser::instance().isSet("d"))
        qApp->setProperty("dfm_headless", true);

    // 安全模式：app 内模块一站式判定（计数判定 + 白名单过滤 + 通知）
    safemode::applyCrashBlacklist();
    DPF_NAMESPACE::LifeCycle::initialize({ kFmPluginInterface, kCommonPluginInterface }, pluginsDirs, buildBlackNames());

    // disbale lazy load if enbale headless
    if (enableHeadless && CommandParser::instance().isSet("d"))
        qCDebug(logAppFileManager) << "hot launch";
    else
        DPF_NAMESPACE::LifeCycle::setLazyloadFilter(lazyLoadFilter);

    qCInfo(logAppFileManager) << "Depend library paths:" << DApplication::libraryPaths();
    qCInfo(logAppFileManager) << "Load plugin paths: " << DPF_NAMESPACE::LifeCycle::pluginPaths();

    // read all plugins in setting paths
    if (!DPF_NAMESPACE::LifeCycle::readPlugins())
        return false;

    // We should make sure that the core plugin is loaded first
    auto corePlugin = DPF_NAMESPACE::LifeCycle::pluginMetaObj(kPluginCore);
    if (corePlugin.isNull())
        return false;
    if (!corePlugin->fileName().contains(kLibCore))
        return false;
    if (!DPF_NAMESPACE::LifeCycle::loadPlugin(corePlugin))
        return false;

    // start filemanager, must called it after core plugin loaded
    CommandParser::instance().bindEvents();

    // load plugins without core
    if (!DPF_NAMESPACE::LifeCycle::loadPlugins())
        return false;

    return true;
}

static void initEnv()
{
    // for qt5platform-plugins load DPlatformIntegration or DPlatformIntegrationParent
    if (qEnvironmentVariableIsEmpty("XDG_CURRENT_DESKTOP")) {
        qputenv("XDG_CURRENT_DESKTOP", "Deepin");
    }

    if (qEnvironmentVariable("CLUTTER_IM_MODULE") == QStringLiteral("fcitx")) {
        setenv("QT_IM_MODULE", "fcitx", 1);
    }

    if (SysInfoUtils::isOpenAsAdmin())
        setEnvForRoot();
}

static void initLog()
{
#ifdef DTKCORE_CLASS_DConfigFile
    LoggerRules::instance().initLoggerRules();
#endif
    dpfLogManager->applySuggestedLogSettings();
}

static void checkUpgrade(SingleApplication *app)
{
    if (!dfm_upgrade::isNeedUpgrade())
        return;

    qCInfo(logAppFileManager) << "try to upgrade in file manager";
    QMap<QString, QString> args;
    args.insert("version", app->applicationVersion());
    args.insert(dfm_upgrade::kArgFileManger, "dde-file-manager");

    QString lib;
    GetUpgradeLibraryPath(lib);

    int ret = dfm_upgrade::tryUpgrade(lib, args);
    if (ret < 0) {
        qCWarning(logAppFileManager) << "something error, exit current process." << app->applicationPid();
        _Exit(-1);
    } else if (ret == 0) {
        // restart self
        app->closeServer();

        auto odlArgs = app->arguments();
        // remove first
        if (!odlArgs.isEmpty())
            odlArgs.pop_front();
        qCInfo(logAppFileManager) << "restart self " << app->applicationFilePath() << odlArgs;
        QProcess::startDetached(app->applicationFilePath(), odlArgs);
        _Exit(-1);
    }

    return;
}

static void autoReleaseMemory()
{
    bool autoRelease = DConfigManager::instance()->value(kDefaultCfgPath, "dfm.memory.autorelease", true).toBool();
    if (!autoRelease)
        return;

    QObject::connect(&timer, &QTimer::timeout, [] {
        float memUsage = SysInfoUtils::getMemoryUsage(getpid());
        if (memUsage > kMemoryThreshold)
            malloc_trim(0);
    });

    timer.start(kTimerInterval);
}

// headless 常驻场景: fork 一个看门狗, 等当前实例退出后重启 -d; 卡死 10s 则强杀。
// 纯 POSIX, 不经 shell, 无注入面; 目标退出后直接 exec dbus-send(与原脚本 exec 等价)。
static void startWatchdog(int targetPid, const QString &appPath)
{
    pid_t wpid = ::fork();
    if (wpid < 0) {   // fork 失败 -> 兜底直接重启 -d
        QProcess::startDetached(appPath, { "-d" });
        return;
    }
    if (wpid != 0)
        return;   // 父进程立即返回(随后 ::exit)

    ::setsid();
    ::signal(SIGTERM, SIG_DFL);   // 解除父进程(SignalHandler/SingleApplication)注册的信号处理
    ::signal(SIGPIPE, SIG_DFL);

    // 仅当 targetPid 仍以本程序身份存活才算"还在运行"; 比对 /proc/<pid>/exe 杜绝 PID 复用误判
    char self[PATH_MAX] {};
    ssize_t sl = ::readlink("/proc/self/exe", self, sizeof(self) - 1);
    char proc[32] {};
    snprintf(proc, sizeof(proc), "/proc/%d/exe", targetPid);
    auto stillAlive = [&] {
        char cur[PATH_MAX] {};
        ssize_t n = ::readlink(proc, cur, sizeof(cur) - 1);
        return sl > 0 && n > 0 && strcmp(self, cur) == 0;
    };

    for (int i = 0; i < 20 && stillAlive(); ++i)   // 最多 20 * 0.5s ≈ 10s
        ::usleep(500 * 1000);

    if (stillAlive()) {
        // 超时仍未退出 -> 强杀卡死的进程(fork 后 Qt 日志不安全, 直写 stderr)
        char buf[96] {};
        snprintf(buf, sizeof(buf), "watchdog[%d]: target %d hung, force killing\n",
                 static_cast<int>(::getpid()), targetPid);
        ::write(STDERR_FILENO, buf, static_cast<size_t>(strlen(buf)));
        ::kill(targetPid, SIGKILL);
        ::_exit(0);
    }

    // 目标已退出 -> 经 StartManager 拉起 -d(等价原脚本 exec dbus-send)
    ::execlp("dbus-send", "dbus-send",
             "--session", "--print-reply",
             "--dest=com.deepin.SessionManager", "--type=method_call",
             "/com/deepin/StartManager", "com.deepin.StartManager.RunCommand",
             "string:dde-file-manager", "array:string:-d",
             static_cast<char *>(nullptr));
    ::_exit(127);   // execlp 仅在失败时返回
}

int main(int argc, char *argv[])
{
    //降低 mmap 阈值到 64KB，使中等大小分配走 mmap 路径
    // mmap 分配的内存 free 时会直接 munmap 归还给操作系统
    // 避免 brk 堆碎片化导致 RSS 无法回落
    mallopt(M_MMAP_THRESHOLD, 64 * 1024);
    initEnv();

    // Warning: set log filter must before QApplication inited
    initLog();

    // Fixed the locale codec to utf-8
    QTextCodec::setCodecForLocale(QTextCodec::codecForName("utf-8"));

    SingleApplication a(argc, argv);

    a.setOrganizationName(ORGANIZATION_NAME);
    a.loadTranslator();
    a.setApplicationDisplayName(a.translate("Application", "File Manager"));
    a.setApplicationVersion(BUILD_VERSION);
    a.setProductIcon(QIcon::fromTheme("dde-file-manager"));
    a.setApplicationAcknowledgementPage("https://www.deepin.org/acknowledgments/" + qApp->applicationName());
    a.setApplicationDescription(a.translate("Application", "File Manager is a powerful and "
                                                           "easy-to-use file management tool, "
                                                           "featured with searching, copying, "
                                                           "trash, compression/decompression, file property "
                                                           "and other useful functions."));
    a.setAttribute(Qt::AA_UseHighDpiPixmaps);
    DPF_NAMESPACE::backtrace::installStackTraceHandler();
    safemode::installCrashCounter();   // 注入崩溃计数写入到 framework signal handler

    CommandParser::instance().process();
    qCWarning(logAppFileManager) << "App version: " << BUILD_VERSION;
    // working dir
    if (CommandParser::instance().isSet("w")) {
        QDir::setCurrent(CommandParser::instance().value("w"));
    }

    // open as root
    if (CommandParser::instance().isSet("r")) {
        qCInfo(logAppFileManager) << "Open as admin";
        a.openAsAdmin();
        return 0;
    }

    if (CommandParser::instance().isSet("h") || CommandParser::instance().isSet("v")) {
        return a.exec();
    }

    const QString &uniqueKey = a.applicationName();

    bool isSingleInstance = true;

    if (!SysInfoUtils::isOpenAsAdmin())
        isSingleInstance = a.setSingleInstance(uniqueKey);

    if (isSingleInstance) {
        autoReleaseMemory();
        // check upgrade
        checkUpgrade(&a);

        if (!pluginsLoad()) {
            qCCritical(logAppFileManager) << "Load pugin failed!";
            abort();
        }

        auto *signalHandler = SignalHandler::instance();
        QObject::connect(signalHandler, &SignalHandler::signalReceived, &a, [&a](int sig) {
            if (sig != SIGTERM)
                return;
            qCInfo(logAppFileManager) << "main: SIGTERM received, quitting main event loop";
            // Don't use headless if SIGTERM, cause system shutdown blocked
            sigtermReceived = true;
            a.quit();
        });
        signalHandler->watchSignal(SIGTERM);
        signalHandler->ignoreSignal(SIGPIPE);
    } else {
        qCWarning(logAppFileManager) << "new client";
        a.handleNewClient(uniqueKey);
        qCWarning(logAppFileManager) << "socket over ------ ";
        ::_exit(0);
    }
    int ret { a.exec() };
    a.closeServer();
    timer.disconnect();
    timer.stop();
    DPF_NAMESPACE::LifeCycle::shutdownPlugins();

    bool enableHeadless { DConfigManager::instance()->value(kDefaultCfgPath, "dfm.headless", false).toBool() };
    if (sigtermReceived)
        qCWarning(logAppFileManager) << "break with !SIGTERM! " << " current pid " << a.applicationPid();

    if (!sigtermReceived && enableHeadless && !SysInfoUtils::isOpenAsAdmin()) {
        // headless 常驻进程场景: 起看门狗在前端实例退出后重新拉起 -d 守护进程
        startWatchdog(a.applicationPid(), QString(argv[0]));
    }

    ::exit(ret);
}
