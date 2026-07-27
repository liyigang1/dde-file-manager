// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TEXTINDEXCREATOR_CRASHHANDLER_H
#define TEXTINDEXCREATOR_CRASHHANDLER_H

// Install signal handlers for all core-dumping signals.  Each handler prints
// a stack trace, clears the process dumpable flag (prctl PR_SET_DUMPABLE 0)
// so the kernel skips core generation, then re-raises the signal so the parent
// still observes CrashExit.
void installCrashHandlerNoCore();

#endif   // TEXTINDEXCREATOR_CRASHHANDLER_H
