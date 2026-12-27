#include <sched.h>
#include <unistd.h>
#define sched_yield zen_sched_yield
#include <harp_api.h>
#undef sched_yield

#include <QtCore/QTimer>
#include <QtGui/QPainter>
#include <QtGui/qpa/qplatformfontdatabase.h>
#include <QtGui/qpa/qplatformintegration.h>
#include <QtGui/qpa/qplatformintegrationplugin.h>
#include <QtGui/qpa/qwindowsysteminterface.h>
#include <QtGui/private/qfreetypefontdatabase_p.h>
#include <QtGui/private/qgenericunixeventdispatcher_p.h>
#include <QtFbSupport/private/qfbbackingstore_p.h>
#include <QtFbSupport/private/qfbscreen_p.h>
#include <QtFbSupport/private/qfbwindow_p.h>
#ifdef HARP_EGL
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <QtGui/QOffscreenSurface>
#include <QtGui/QOpenGLContext>
#include <QtGui/private/qeglconvenience_p.h>
#include <QtGui/private/qeglpbuffer_p.h>
#include <QtGui/private/qeglplatformcontext_p.h>
#endif

static Qt::KeyboardModifiers harpMods(uint32_t m)
{
    Qt::KeyboardModifiers r;
    if (m & HARP_MOD_SHIFT) r |= Qt::ShiftModifier;
    if (m & HARP_MOD_CTRL) r |= Qt::ControlModifier;
    if (m & HARP_MOD_ALT) r |= Qt::AltModifier;
    return r;
}

static int harpKey(const harp_event_t &e)
{
    static const struct { int code, key; } map[] = {
        {KEY_ESC, Qt::Key_Escape}, {KEY_ENTER, Qt::Key_Return}, {KEY_KPENTER, Qt::Key_Enter},
        {KEY_BACKSPACE, Qt::Key_Backspace}, {KEY_TAB, Qt::Key_Tab}, {KEY_DELETE, Qt::Key_Delete},
        {KEY_INSERT, Qt::Key_Insert}, {KEY_HOME, Qt::Key_Home}, {KEY_END, Qt::Key_End},
        {KEY_PAGEUP, Qt::Key_PageUp}, {KEY_PAGEDOWN, Qt::Key_PageDown}, {KEY_LEFT, Qt::Key_Left},
        {KEY_RIGHT, Qt::Key_Right}, {KEY_UP, Qt::Key_Up}, {KEY_DOWN, Qt::Key_Down},
        {KEY_LEFTSHIFT, Qt::Key_Shift}, {KEY_RIGHTSHIFT, Qt::Key_Shift},
        {KEY_LEFTCTRL, Qt::Key_Control}, {KEY_RIGHTCTRL, Qt::Key_Control},
        {KEY_LEFTALT, Qt::Key_Alt}, {KEY_F1, Qt::Key_F1}, {KEY_F2, Qt::Key_F2}, {KEY_F3, Qt::Key_F3},
        {KEY_F4, Qt::Key_F4}, {KEY_F5, Qt::Key_F5}, {KEY_F6, Qt::Key_F6}, {KEY_F10, Qt::Key_F10},
        {KEY_F11, Qt::Key_F11}};
    for (const auto &k : map)
        if (k.code == e.code)
            return k.key;
    static const char *rows[] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
    static const int first[] = {KEY_Q, KEY_A, KEY_Z};
    for (int r = 0; r < 3; r++)
        if (e.code >= first[r] && e.code < first[r] + int(strlen(rows[r])))
            return rows[r][e.code - first[r]];
    return e.key >= 0x20 && e.key < 0x7f ? QChar(e.key).toUpper().unicode() : 0;
}

class HarpScreen : public QFbScreen
{
public:
    bool initialize() override
    {
        mGeometry = QRect(0, 0, 900, 600);
        mDepth = 32;
        mFormat = QImage::Format_RGB32;
        mPhysicalSize = QSizeF(238, 159);
        hw = harp_online() ? harp_open("Qt", 60, 40, 900, 600) : nullptr;
        if (!hw)
            return false;
        harp_set_resizable(hw, 480, 320);
        QFbScreen::initializeCompositor();
        QObject::connect(&timer, &QTimer::timeout, [this] { poll(); });
        timer.start(8);
        return true;
    }

    ~HarpScreen() override
    {
        if (hw)
            harp_close(hw);
    }

    QRegion doRedraw() override
    {
        const QRegion touched = QFbScreen::doRedraw();
        if (!touched.isEmpty())
            present();
        return touched;
    }

    void present()
    {
        QImage out(reinterpret_cast<uchar *>(hw->buf), hw->w, hw->h, hw->w * 4, QImage::Format_RGB32);
        QPainter p(&out);
        p.drawImage(0, 0, mScreenImage);
        p.end();
        harp_flush(hw);
    }

    void retitle(const QString &title) { harp_retitle(hw, title.toUtf8().constData()); }

    QWindow *primary = nullptr;

private:
    void resize(int w, int h)
    {
        if (harp_resize(hw, w, h) != 0)
            return;
        setGeometry(QRect(0, 0, hw->w, hw->h));
        if (primary && primary->handle())
            primary->handle()->setGeometry(mGeometry);
        setDirty(mGeometry);
    }

    void poll()
    {
        harp_event_t e;
        while (harp_poll_event(hw, &e)) {
            const QPointF pos(e.x, e.y);
            switch (e.type) {
            case HARP_EVENT_CLOSE_REQ:
                if (primary)
                    QWindowSystemInterface::handleCloseEvent(primary);
                break;
            case HARP_EVENT_RESIZE:
                resize(e.w, e.h);
                break;
            case HARP_EVENT_EXPOSE:
                present();
                break;
            case HARP_EVENT_FOCUS:
                if (primary)
                    QWindowSystemInterface::handleFocusWindowChanged(primary, Qt::ActiveWindowFocusReason);
                break;
            case HARP_EVENT_MOUSE_MOVE:
                QWindowSystemInterface::handleMouseEvent(nullptr, pos, pos, buttons, Qt::NoButton,
                                                         QEvent::MouseMove, harpMods(e.modifiers));
                break;
            case HARP_EVENT_MOUSE_BUTTON: {
                const Qt::MouseButton b = e.code == BTN_LEFT ? Qt::LeftButton
                    : e.code == BTN_RIGHT ? Qt::RightButton
                    : e.code == BTN_MIDDLE ? Qt::MiddleButton : Qt::NoButton;
                buttons.setFlag(b, e.value != 0);
                QWindowSystemInterface::handleMouseEvent(nullptr, pos, pos, buttons, b,
                    e.value ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease, harpMods(e.modifiers));
                break;
            }
            case HARP_EVENT_MOUSE_WHEEL:
                QWindowSystemInterface::handleWheelEvent(nullptr, pos, pos, QPoint(),
                    QPoint(0, e.value * 120), harpMods(e.modifiers));
                break;
            case HARP_EVENT_KEY: {
                QString text;
                if (e.value && !(e.modifiers & (HARP_MOD_CTRL | HARP_MOD_ALT)) && e.key >= 0x20 && e.key < 0x7f)
                    text = QChar(e.key);
                QWindowSystemInterface::handleKeyEvent(nullptr, e.value ? QEvent::KeyPress : QEvent::KeyRelease,
                    harpKey(e), harpMods(e.modifiers), text, e.value == 2);
                break;
            }
            }
        }
    }

    harp_window_t *hw = nullptr;
    Qt::MouseButtons buttons;
    QTimer timer;
};

class HarpWindow : public QFbWindow
{
public:
    HarpWindow(QWindow *w, HarpScreen *s) : QFbWindow(w), screenImpl(s)
    {
        if (!s->primary && w->type() == Qt::Window) {
            s->primary = w;
            QFbWindow::setGeometry(s->geometry());
        }
    }

    ~HarpWindow() override
    {
        if (screenImpl->primary == window())
            screenImpl->primary = nullptr;
    }

    void setGeometry(const QRect &r) override
    {
        QFbWindow::setGeometry(screenImpl->primary == window() ? screenImpl->geometry() : r);
    }

    void setWindowTitle(const QString &title) override
    {
        if (screenImpl->primary == window())
            screenImpl->retitle(title);
    }

private:
    HarpScreen *screenImpl;
};

#ifdef HARP_EGL
class HarpContext : public QEGLPlatformContext
{
public:
    using QEGLPlatformContext::QEGLPlatformContext;
    EGLSurface eglSurfaceForPlatformSurface(QPlatformSurface *s) override
    {
        return static_cast<QEGLPbuffer *>(s)->pbuffer();
    }
};
#endif

class HarpIntegration : public QPlatformIntegration
{
public:
    void initialize() override
    {
        screen = new HarpScreen;
        if (!screen->initialize())
            qFatal("harp: window manager unreachable");
        QWindowSystemInterface::handleScreenAdded(screen);
    }

    ~HarpIntegration() override
    {
        QWindowSystemInterface::handleScreenRemoved(screen);
    }

    bool hasCapability(Capability cap) const override
    {
        switch (cap) {
        case ThreadedPixmaps:
            return true;
#ifdef HARP_EGL
        case OpenGL:
            return true;
#endif
        case WindowManagement:
            return false;
        default:
            return QPlatformIntegration::hasCapability(cap);
        }
    }

    QPlatformWindow *createPlatformWindow(QWindow *w) const override { return new HarpWindow(w, screen); }
    QPlatformBackingStore *createPlatformBackingStore(QWindow *w) const override { return new QFbBackingStore(w); }
    QAbstractEventDispatcher *createEventDispatcher() const override { return createUnixEventDispatcher(); }
    QPlatformFontDatabase *fontDatabase() const override { return &fonts; }

#ifdef HARP_EGL
    QPlatformOpenGLContext *createPlatformOpenGLContext(QOpenGLContext *c) const override
    {
        return new HarpContext(c->format(), c->shareHandle(), display());
    }

    QPlatformOffscreenSurface *createPlatformOffscreenSurface(QOffscreenSurface *s) const override
    {
        return new QEGLPbuffer(display(), s->requestedFormat(), s);
    }
#endif

private:
#ifdef HARP_EGL
    EGLDisplay display() const
    {
        if (dpy == EGL_NO_DISPLAY) {
            dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
            eglInitialize(dpy, nullptr, nullptr);
        }
        return dpy;
    }
    mutable EGLDisplay dpy = EGL_NO_DISPLAY;
#endif
    HarpScreen *screen = nullptr;
    mutable QFreeTypeFontDatabase fonts;
};

class QHarpIntegrationPlugin : public QPlatformIntegrationPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformIntegrationFactoryInterface_iid FILE "harp.json")
public:
    QPlatformIntegration *create(const QString &system, const QStringList &) override
    {
        if (system.compare(QLatin1String("harp"), Qt::CaseInsensitive))
            return nullptr;
        if (qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR"))
            qputenv("QT_QPA_FONTDIR", "/lib/fonts");
        return new HarpIntegration;
    }
};

#include "main.moc"
