// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef OPTICALSHARE_H
#define OPTICALSHARE_H

#include "serverplugin_opticalshare_global.h"

#include <dfm-framework/dpf.h>

class OpticalShareDBus;
SERVERPOPTICALSHARE_BEGIN_NAMESPACE

class OpticalShare : public DPF_NAMESPACE::Plugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.deepin.plugin.server" FILE "opticalshare.json")

public:
    virtual void initialize() override;
    virtual bool start() override;

private:
    QScopedPointer<OpticalShareDBus> mng;
};

SERVERPOPTICALSHARE_END_NAMESPACE
#endif   // OPTICALSHARE_H
