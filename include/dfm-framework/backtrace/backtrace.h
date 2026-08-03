// SPDX-FileCopyrightText: 2020 - 2023 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef BACKTRACE_H
#define BACKTRACE_H

#include <dfm-framework/dfm_framework_global.h>

DPF_BEGIN_NAMESPACE
namespace backtrace {

// 注册崩溃信号 handler，打印栈；触发前先调 crash hook（如有）。
void installStackTraceHandler();

// 通用崩溃回调：业务方可注册崩溃时执行的处理。
// 在 signal handler 中被调用，必须 async-signal-safe（仅用 POSIX async-signal-safe 函数）。
// hook 在栈打印之前、raise 之前执行。仅崩溃类信号（SIGSEGV/SIGBUS/SIGABRT/SIGFPE/SIGILL）触发。
using CrashHook = void (*)(int);
void setCrashHook(CrashHook hook);

}
DPF_END_NAMESPACE
#endif   // BACKTRACE_H
