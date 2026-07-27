// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "crashhandler.h"

#include <QCoreApplication>

#include <csignal>
#include <sstream>

#include <execinfo.h>
#include <cxxabi.h>
#include <dlfcn.h>
#include <sys/prctl.h>

#include "plugins/extractor_plugin_global.h"

EXTRACTOR_PLUGIN_BEGIN_NAMESPACE

// All signals whose default disposition is "core dump" (see signal(7)).
// Covering them ensures every crash path suppresses core generation.
static const int kCoreDumpSignals[] = {
    SIGQUIT,   // 3  quit from terminal
    SIGILL,    // 4  illegal instruction
    SIGTRAP,   // 5  trace/breakpoint trap
    SIGABRT,   // 6  abort()
    SIGBUS,    // 7  bus error (misaligned / inaccessible)
    SIGFPE,    // 8  arithmetic exception
    SIGSEGV,   // 11 invalid memory reference
    SIGXCPU,   // 24 CPU time limit exceeded
    SIGXFSZ,   // 25 file size limit exceeded
    SIGSYS     // 31 bad system call (SEGV)
};

static std::string demangle(void *value)
{
    if (!value)
        return "";

    std::ostringstream ostream;
    ostream.imbue(std::locale::classic());
    ostream << value << " : ";
    Dl_info info = { nullptr, nullptr, nullptr, nullptr };
    if (dladdr(value, &info) == 0) {
        ostream << "???";
    } else {
        if (info.dli_sname) {
            int status = 0;
            char *demangledName = abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status);
            if (demangledName) {
                ostream << demangledName;
                free(demangledName);
            } else {
                ostream << info.dli_sname;
            }
        } else {
            ostream << "???";
        }

        long offset = reinterpret_cast<char *>(value) - reinterpret_cast<char *>(info.dli_saddr);
        ostream << std::hex << " + 0x" << offset;

        if (info.dli_fname)
            ostream << " @ " << info.dli_fname;
    }
    return ostream.str();
}

static void printStack(void *frames[], int numFrames)
{
    for (int i = 0; i < numFrames; ++i) {
        const std::string &stackInfo = demangle(frames[i]);
        fmCritical("* %d>  %s", i, stackInfo.data());
    }
}

static void printStack(int firstFramesToSkip)
{
    const int kMaxFrames = 100;
    void *frames[kMaxFrames];

    auto numFrames = ::backtrace(frames, kMaxFrames);
    if (numFrames > firstFramesToSkip)
        printStack(&frames[firstFramesToSkip], numFrames - firstFramesToSkip);
}

static void crashHandlerNoCore(int sig)
{
    // reset to default handler
    signal(sig, SIG_DFL);
    fmCritical("Received signal %d (%s)", sig, strsignal(sig));

    QString head = QString("****************** %0 crashed backtrace ******************")
                           .arg(qApp->applicationName());
    QString end { head.size(), '*' };
    fmCritical("%s", head.toStdString().data());

    // skip the top three signal handler related frames
    printStack(3);

    fmCritical("%s", end.toStdString().data());

    // Mark the process non-dumpable so the kernel skips core generation.
    // This works under both Qt and systemd-coredump.  Re-raise the signal
    // so the process is still killed by signal (CrashExit preserved for
    // the parent ControllerPipe).
    ::prctl(PR_SET_DUMPABLE, 0);
    ::raise(sig);
}

EXTRACTOR_PLUGIN_END_NAMESPACE

void installCrashHandlerNoCore()
{
    for (int sig : EXTRACTOR_PLUGIN_NAMESPACE::kCoreDumpSignals)
        signal(sig, EXTRACTOR_PLUGIN_NAMESPACE::crashHandlerNoCore);
}
