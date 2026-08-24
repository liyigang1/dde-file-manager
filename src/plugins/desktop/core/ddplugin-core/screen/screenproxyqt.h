// SPDX-FileCopyrightText: 2021 - 2023 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef SCREENPROXYQT_H
#define SCREENPROXYQT_H

#include "ddplugin_core_global.h"

#include <dfm-base/interfaces/screen/abstractscreenproxy.h>

class QScreen;
class QTimer;

DDPCORE_BEGIN_NAMESPACE

class ScreenProxyQt : public DFMBASE_NAMESPACE::AbstractScreenProxy
{
    Q_OBJECT
public:
    explicit ScreenProxyQt(QObject *parent = nullptr);
    DFMBASE_NAMESPACE::ScreenPointer primaryScreen() override;
    QList<DFMBASE_NAMESPACE::ScreenPointer> screens() const override;
    QList<DFMBASE_NAMESPACE::ScreenPointer> logicScreens() const override;
    DFMBASE_NAMESPACE::ScreenPointer screen(const QString &name) const override;
    qreal devicePixelRatio() const override;
    DFMBASE_NAMESPACE::DisplayMode displayMode() const override;
    void reset() override;

public slots:
    void onPrimaryChanged();
private slots:
    void onScreenAdded(QScreen *screen);
    void onScreenRemoved(QScreen *screen);
    void onScreenGeometryChanged(const QRect &);
    void onScreenAvailableGeometryChanged(const QRect &);
    void onDockChanged();

protected:
    void processEvent() override;
    bool checkUsedScreens();

private:
    void connectScreen(DFMBASE_NAMESPACE::ScreenPointer);
    void disconnectScreen(DFMBASE_NAMESPACE::ScreenPointer);
    /*!
     * \brief 消费"模式最近切换"标志：读取后立即重置并停止超时定时器。
     *
     * 用于在 validPrimaryChanged 中抑制模式切换后延迟到达的冗余 PrimaryChanged 事件。
     * 采用 consume 语义确保只抑制第一次冗余信号。
     */
    bool consumeModeChangedRecently();
    friend bool validPrimaryChanged(ScreenProxyQt *proxy);

private:
    QMap<QScreen *, DFMBASE_NAMESPACE::ScreenPointer> screenMap;
    bool m_modeChangedRecently = false;
    QTimer *m_modeChangedResetTimer = nullptr;
};

DDPCORE_END_NAMESPACE
#endif   // SCREENPROXYXCB_H
