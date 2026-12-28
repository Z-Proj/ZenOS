#include "qxtglobalshortcut_p.h"

bool QxtGlobalShortcutPrivate::nativeEventFilter(const QByteArray &, void *, qintptr *)
{
    return false;
}

quint32 QxtGlobalShortcutPrivate::nativeModifiers(Qt::KeyboardModifiers modifiers)
{
    return static_cast<quint32>(modifiers);
}

quint32 QxtGlobalShortcutPrivate::nativeKeycode(Qt::Key key)
{
    return static_cast<quint32>(key);
}

bool QxtGlobalShortcutPrivate::registerShortcut(quint32, quint32)
{
    return false;
}

bool QxtGlobalShortcutPrivate::unregisterShortcut(quint32, quint32)
{
    return false;
}
