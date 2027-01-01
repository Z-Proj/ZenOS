#include <sched.h>
#include <unistd.h>
#define sched_yield zen_sched_yield
#include <harp_api.h>
#undef sched_yield

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/qpa/qplatformbackingstore.h>
#include <QtGui/qpa/qplatformclipboard.h>
#include <QtCore/QMimeData>
#include <QtGui/qpa/qplatformscreen.h>
#include <QtGui/qpa/qplatformwindow.h>
#include <QtGui/QPainter>
#include <QtGui/qpa/qplatformfontdatabase.h>
#include <QtGui/qpa/qplatformintegration.h>
#include <QtGui/qpa/qplatformintegrationplugin.h>
#include <QtGui/qpa/qwindowsysteminterface.h>
#include <QtGui/private/qfreetypefontdatabase_p.h>
#include <QtGui/private/qgenericunixeventdispatcher_p.h>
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

class HarpScreen : public QPlatformScreen
{
public:
    QRect geometry() const override { return QRect(0, 0, 1280, 720); }
    int depth() const override { return 32; }
    QImage::Format format() const override { return QImage::Format_RGB32; }
    QSizeF physicalSize() const override { return QSizeF(339, 191); }
};

class HarpWindow;
static QList<HarpWindow *> harpWindows;
static QPointer<QWindow> harpActive;

class HarpWindow : public QPlatformWindow
{
public:
    explicit HarpWindow(QWindow *w) : QPlatformWindow(w) {}
    ~HarpWindow() override { hide(); }

    bool overlay() const
    {
        const Qt::WindowType t = window()->type();
        return window()->parent() || t == Qt::Popup || t == Qt::ToolTip;
    }

    HarpWindow *host()
    {
        if (!overlay())
            return this;
        for (QWindow *w = window()->parent() ? window()->parent() : window()->transientParent(); w;
             w = w->parent() ? w->parent() : w->transientParent()) {
            auto *p = static_cast<HarpWindow *>(w->handle());
            if (p && p->hw)
                return p;
        }
        if (harpActive && harpActive->handle() && static_cast<HarpWindow *>(harpActive->handle())->hw)
            return static_cast<HarpWindow *>(harpActive->handle());
        for (HarpWindow *p : std::as_const(harpWindows))
            if (p->hw)
                return p;
        return nullptr;
    }

    QPoint offset(HarpWindow *h) const
    {
        const QPoint d = geometry().topLeft() - h->geometry().topLeft();
        return QPoint(qBound(0, d.x(), qMax(0, h->hw->w - geometry().width())),
                      qBound(0, d.y(), qMax(0, h->hw->h - geometry().height())));
    }

    void present()
    {
        if (!hw)
            return;
        QImage out(reinterpret_cast<uchar *>(hw->buf), hw->w, hw->h, hw->w * 4, QImage::Format_RGB32);
        out.fill(Qt::black);
        QPainter p(&out);
        p.drawImage(0, 0, image);
        for (HarpWindow *o : std::as_const(harpWindows))
            if (o->overlay() && o->host() == this)
                p.drawImage(o->offset(this), o->image);
        p.end();
        harp_flush(hw);
    }

    void refresh()
    {
        if (HarpWindow *h = host())
            h->present();
    }

    void setVisible(bool visible) override
    {
        if (!visible) {
            hide();
            QWindowSystemInterface::handleExposeEvent(window(), QRegion());
            return;
        }
        if (!harpWindows.contains(this)) {
            if (!overlay())
                open();
            harpWindows.append(this);
        }
        expose();
    }

    void setGeometry(const QRect &r) override
    {
        QRect g = r;
        if (hw) {
            const QSize s = r.size().boundedTo(QSize(1280, 720));
            harp_resize(hw, s.width(), s.height());
            g.setSize(QSize(hw->w, hw->h));
        }
        QPlatformWindow::setGeometry(g);
        QWindowSystemInterface::handleGeometryChange(window(), g);
        if (harpWindows.contains(this))
            expose();
    }

    void setWindowTitle(const QString &title) override
    {
        if (hw)
            harp_retitle(hw, title.toUtf8().constData());
    }

    void poll()
    {
        const QPointer<QWindow> self = window();
        harp_event_t e;
        while (self && hw && harp_poll_event(hw, &e)) {
            switch (e.type) {
            case HARP_EVENT_CLOSE_REQ:
                QWindowSystemInterface::handleCloseEvent(window());
                break;
            case HARP_EVENT_RESIZE:
                setGeometry(QRect(geometry().topLeft(), QSize(e.w, e.h)));
                break;
            case HARP_EVENT_EXPOSE:
                present();
                break;
            case HARP_EVENT_FOCUS:
                harpActive = window();
                QWindowSystemInterface::handleFocusWindowChanged(window(), Qt::ActiveWindowFocusReason);
                break;
            case HARP_EVENT_MOUSE_MOVE:
                mouse(e, Qt::NoButton, QEvent::MouseMove);
                break;
            case HARP_EVENT_MOUSE_BUTTON: {
                const Qt::MouseButton b = e.code == BTN_LEFT ? Qt::LeftButton
                    : e.code == BTN_RIGHT ? Qt::RightButton
                    : e.code == BTN_MIDDLE ? Qt::MiddleButton : Qt::NoButton;
                buttons.setFlag(b, e.value != 0);
                mouse(e, b, e.value ? QEvent::MouseButtonPress : QEvent::MouseButtonRelease);
                break;
            }
            case HARP_EVENT_MOUSE_WHEEL: {
                QPointF local, global;
                QWindow *t = target(QPoint(e.x, e.y), local, global);
                QWindowSystemInterface::handleWheelEvent(t, local, global, QPoint(),
                    QPoint(0, e.value * 120), harpMods(e.modifiers));
                break;
            }
            case HARP_EVENT_KEY: {
                QString text;
                if (e.value && !(e.modifiers & (HARP_MOD_CTRL | HARP_MOD_ALT)) && e.key >= 0x20 && e.key < 0x7f)
                    text = QChar(e.key);
                QWindowSystemInterface::handleKeyEvent(window(), e.value ? QEvent::KeyPress : QEvent::KeyRelease,
                    harpKey(e), harpMods(e.modifiers), text, e.value == 2);
                break;
            }
            }
        }
    }

    harp_window_t *hw = nullptr;
    QImage image;

private:
    void open()
    {
        static int opened = 0;
        QSize s = geometry().size();
        if (!opened && window()->type() == Qt::Window)
            s = QSize(900, 600);
        if (s.isEmpty())
            s = QSize(640, 480);
        s = s.boundedTo(QSize(1280, 720));
        const int step = 40 * (opened++ % 8);
        const QByteArray title = window()->title().toUtf8();
        hw = harp_open(title.isEmpty() ? "Qt" : title.constData(), 60 + step, 40 + step, s.width(), s.height());
        if (!hw)
            return;
        const QSize min = window()->minimumSize();
        if (min.isEmpty() || min != window()->maximumSize())
            harp_set_resizable(hw, qBound(200, min.width(), s.width()), qBound(100, min.height(), s.height()));
        const QRect g(geometry().topLeft(), s);
        QPlatformWindow::setGeometry(g);
        QWindowSystemInterface::handleGeometryChange(window(), g);
    }

    void hide()
    {
        if (!harpWindows.removeOne(this))
            return;
        if (hw) {
            harp_close(hw);
            hw = nullptr;
        } else {
            refresh();
        }
    }

    void expose()
    {
        QWindowSystemInterface::handleExposeEvent(window(), QRect(QPoint(), geometry().size()));
    }

    QWindow *target(const QPoint &p, QPointF &local, QPointF &global)
    {
        HarpWindow *t = this;
        QPoint at;
        for (int i = harpWindows.size() - 1; i >= 0; --i) {
            HarpWindow *o = harpWindows.at(i);
            if (!o->overlay() || o->host() != this)
                continue;
            const QPoint off = o->offset(this);
            if (grab ? grab == o->window() : QRect(off, o->geometry().size()).contains(p)) {
                t = o;
                at = off;
                break;
            }
        }
        local = p - at;
        global = t->geometry().topLeft() + p - at;
        return t->window();
    }

    void mouse(const harp_event_t &e, Qt::MouseButton b, QEvent::Type type)
    {
        QPointF local, global;
        QWindow *t = target(QPoint(e.x, e.y), local, global);
        if (type == QEvent::MouseButtonPress && !grab)
            grab = t;
        if (!buttons)
            grab = nullptr;
        QWindowSystemInterface::handleMouseEvent(t, local, global, buttons, b, type, harpMods(e.modifiers));
    }

    Qt::MouseButtons buttons;
    QPointer<QWindow> grab;
};

class HarpStore : public QPlatformBackingStore
{
public:
    using QPlatformBackingStore::QPlatformBackingStore;
    QPaintDevice *paintDevice() override { return &image; }
    void resize(const QSize &size, const QRegion &) override
    {
        if (image.size() != size) {
            image = QImage(size, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::black);
        }
    }
    void flush(QWindow *w, const QRegion &, const QPoint &) override
    {
        if (auto *h = static_cast<HarpWindow *>(w->handle())) {
            h->image = image.copy();
            h->refresh();
        }
    }
    QImage toImage() const override { return image; }

private:
    QImage image;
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

#ifndef QT_NO_CLIPBOARD
class HarpClipboard : public QPlatformClipboard
{
public:
    QMimeData *mimeData(QClipboard::Mode mode) override
    {
        if (mode != QClipboard::Clipboard)
            return QPlatformClipboard::mimeData(mode);
        static char text[65536];
        const size_t n = harp_paste(text, sizeof(text));
        data.setText(QString::fromUtf8(text, qsizetype(n)));
        return &data;
    }

    void setMimeData(QMimeData *mime, QClipboard::Mode mode) override
    {
        if (mode != QClipboard::Clipboard) {
            QPlatformClipboard::setMimeData(mime, mode);
            return;
        }
        if (mime && mime->hasText())
            harp_copy(mime->text().toUtf8().constData());
        delete mime;
        emitChanged(mode);
    }

    bool supportsMode(QClipboard::Mode mode) const override { return mode == QClipboard::Clipboard; }

private:
    QMimeData data;
};
#endif

class HarpIntegration : public QPlatformIntegration
{
public:
    void initialize() override
    {
        if (!harp_online())
            qFatal("harp: window manager unreachable");
        screen = new HarpScreen;
        QWindowSystemInterface::handleScreenAdded(screen);
        QObject::connect(&timer, &QTimer::timeout, [] {
            QList<QPointer<QWindow>> open;
            for (HarpWindow *w : std::as_const(harpWindows))
                if (w->hw)
                    open.append(w->window());
            for (const auto &w : std::as_const(open))
                if (w && w->handle())
                    static_cast<HarpWindow *>(w->handle())->poll();
        });
        timer.start(8);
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

    QPlatformWindow *createPlatformWindow(QWindow *w) const override { return new HarpWindow(w); }
    QPlatformBackingStore *createPlatformBackingStore(QWindow *w) const override { return new HarpStore(w); }
    QAbstractEventDispatcher *createEventDispatcher() const override { return createUnixEventDispatcher(); }
    QPlatformFontDatabase *fontDatabase() const override { return &fonts; }
#ifndef QT_NO_CLIPBOARD
    QPlatformClipboard *clipboard() const override
    {
        static HarpClipboard shared;
        return &shared;
    }
#endif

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
    QTimer timer;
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
