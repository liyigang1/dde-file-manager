// SPDX-FileCopyrightText: 2020 - 2023 UnionTech Software Technology Co., Ltd.
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <dfm-base/interfaces/screen/abstractscreenproxy.h>

#include <QTimer>
#include <QDebug>

namespace dfmbase {
/*!
 * \brief The AbstractScreenProxy class
 * 屏幕代理创建类，可实现但不限于平台xcb与wayland
 * 此类为扩展类型，接口最终会在ScreenService中集成并使用
 */

/*!
 * \brief AbstractScreenProxy::AbstractScreenProxy
 * \param parent
 */
AbstractScreenProxy::AbstractScreenProxy(QObject *parent)
    : QObject(parent)
{
    eventShot = new QTimer(this);
    eventShot->setSingleShot(true);
    QObject::connect(eventShot, &QTimer::timeout, this, [=]() {
        // 记录处理前已存在的事件键集合，processEvent 执行期间信号处理函数可能通过
        // appendEvent 同步添加新事件，这些新事件不应被丢弃
        const QList<AbstractScreenProxy::Event> keysBefore = events.uniqueKeys();
        processEvent();
        // 仅移除处理前已存在的键，保留处理期间通过 appendEvent 新增的事件
        for (const auto &key : keysBefore) {
            events.remove(key);
        }
        // 仅清除 processEvent 直接插入且不在 keysBefore 中的 kMode/kScreen
        // 避免误删处理期间通过 appendEvent 新增的同类型事件
        if (!keysBefore.contains(AbstractScreenProxy::kMode))
            events.remove(AbstractScreenProxy::kMode);
        if (!keysBefore.contains(AbstractScreenProxy::kScreen))
            events.remove(AbstractScreenProxy::kScreen);
    });
}

DisplayMode AbstractScreenProxy::lastChangedMode() const
{
    return lastMode;
}

void AbstractScreenProxy::appendEvent(AbstractScreenProxy::Event e)
{
    qCDebug(logDFMBase) << "append event" << e << "current size" << (events.size() + 1);
    // 收集短时间内爆发出的事件，合并处理，优化响应速度
    events.insert(e, 0);

    eventShot->stop();
    eventShot->start(100);
}

}
