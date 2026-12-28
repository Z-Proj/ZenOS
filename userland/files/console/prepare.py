import os
import sys

qterm_src = sys.argv[1]
qtw_src = sys.argv[2]


def sub(base, rel, old, new):
    p = os.path.join(base, rel)
    with open(p, 'r', errors='surrogateescape') as f:
        s = f.read()
    if new in s:
        return
    assert old in s, (rel, old)
    with open(p, 'w', errors='surrogateescape') as f:
        f.write(s.replace(old, new, 1))


sub(
    qterm_src,
    'src/main.cpp',
    '#include <QtGlobal>',
    '#include <QtGlobal>\n#include <QResource>',
)

sub(
    qterm_src,
    'src/main.cpp',
    'int main(int argc, char *argv[])\n{',
    'int main(int argc, char *argv[])\n{\n    Q_INIT_RESOURCE(qtermwidget);',
)

sub(
    qterm_src,
    'src/main.cpp',
    '''    if (!app->isPrimaryInstance())
    {
        app->requestDropDown();
        return 0;
    }''',
    '''#ifdef HAVE_QDBUS
    if (!app->isPrimaryInstance())
    {
        app->requestDropDown();
        return 0;
    }
#endif''',
)

sub(
    qterm_src,
    'src/main.cpp',
    '    QTerminalApp *app = QTerminalApp::Instance(argc, argv);',
    '''    QTerminalApp *app = QTerminalApp::Instance(argc, argv);
#ifdef ZENOS
    app->setStyle(QStringLiteral("Fusion"));
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.h',
    '''namespace LayerShellQt {
    class Window;
}''',
    '''#ifndef ZENOS
namespace LayerShellQt {
    class Window;
}
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    'twl.at(0)->setSize(m_initialSize.width(), m_initialSize.height());',
    'twl.at(0)->impl()->setSize(QSize(m_initialSize.width(), m_initialSize.height()));',
)

sub(
    qterm_src,
    'src/termwidget.cpp',
    '\nvoid TermWidget::handleNotificationAction(uint id, QString action)\n',
    '\n#endif\n}\n\n#ifdef HAVE_QDBUS\n\nvoid TermWidget::handleNotificationAction(uint id, QString action)\n',
)

sub(
    qtw_src,
    'lib/TerminalDisplay.cpp',
    '''bool TerminalDisplay::event(QEvent* event)
{
  bool eventHandled = false;''',
    '''bool TerminalDisplay::event(QEvent* event)
{
  if (event->type() == QEvent::KeyPress) {
    auto *keyEvent = static_cast<QKeyEvent *>(event);
    if (keyEvent->key() == Qt::Key_Tab) {
      keyPressEvent(keyEvent);
      return true;
    }
  }
  bool eventHandled = false;''',
)

sub(
    qtw_src,
    'lib/kptyprocess.cpp',
    '''KPtyProcess::~KPtyProcess()
{
    Q_D(KPtyProcess);

    if (state() != QProcess::NotRunning && d->addUtmp)
    {
        d->pty->logout();
        disconnect(this, &QProcess::stateChanged, this, nullptr);
    }
}''',
    '''KPtyProcess::~KPtyProcess()
{
    Q_D(KPtyProcess);
    disconnect(this, &QProcess::stateChanged, this, nullptr);

    if (state() != QProcess::NotRunning && d->addUtmp)
        d->pty->logout();
}''',
)

sub(
    qterm_src,
    'src/mainwindow.h',
    '    LayerShellQt::Window *m_layerWindow;',
    '''#ifndef ZENOS
    LayerShellQt::Window *m_layerWindow;
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    '''#include <LayerShellQt/Shell>
#include <LayerShellQt/Window>''',
    '''#ifndef ZENOS
#include <LayerShellQt/Shell>
#include <LayerShellQt/Window>
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    '''      m_dropMode(dropMode),
      m_layerWindow(nullptr)''',
    '''      m_dropMode(dropMode)
#ifndef ZENOS
      , m_layerWindow(nullptr)
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    '''    if (QGuiApplication::platformName() == QStringLiteral("wayland"))
    {
        winId();
        if (QWindow *win = windowHandle())
        {
            m_layerWindow = LayerShellQt::Window::get(win);
            if (m_layerWindow)
            {
                m_layerWindow->setLayer(LayerShellQt::Window::Layer::LayerOverlay);
                m_layerWindow->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
                LayerShellQt::Window::Anchors anchors = {LayerShellQt::Window::AnchorTop
                                                         | LayerShellQt::Window::AnchorBottom
                                                         | LayerShellQt::Window::AnchorLeft
                                                         | LayerShellQt::Window::AnchorRight};
                m_layerWindow->setAnchors(anchors);
                m_layerWindow->setScope(QStringLiteral("dropdown_terminal"));
                m_layerWindow->setWantsToBeOnActiveScreen(true);
            }
        }
    }''',
    '''#ifndef ZENOS
    if (QGuiApplication::platformName() == QStringLiteral("wayland"))
    {
        winId();
        if (QWindow *win = windowHandle())
        {
            m_layerWindow = LayerShellQt::Window::get(win);
            if (m_layerWindow)
            {
                m_layerWindow->setLayer(LayerShellQt::Window::Layer::LayerOverlay);
                m_layerWindow->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
                LayerShellQt::Window::Anchors anchors = {LayerShellQt::Window::AnchorTop
                                                         | LayerShellQt::Window::AnchorBottom
                                                         | LayerShellQt::Window::AnchorLeft
                                                         | LayerShellQt::Window::AnchorRight};
                m_layerWindow->setAnchors(anchors);
                m_layerWindow->setScope(QStringLiteral("dropdown_terminal"));
                m_layerWindow->setWantsToBeOnActiveScreen(true);
            }
        }
    }
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    '''            if (!m_layerWindow || m_layerWindow->layer() == LayerShellQt::Window::Layer::LayerOverlay)
            {
                hide();
            }''',
    '''#ifndef ZENOS
            if (!m_layerWindow || m_layerWindow->layer() == LayerShellQt::Window::Layer::LayerOverlay)
            {
                hide();
            }
#else
            hide();
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    '''    else if (event->type() == QEvent::WindowBlocked && m_layerWindow && m_dropMode)''',
    '''#ifndef ZENOS
    else if (event->type() == QEvent::WindowBlocked && m_layerWindow && m_dropMode)''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    '''    else if (event->type() == QEvent::WindowUnblocked && m_layerWindow && m_dropMode)
    {
        // Restore the overlay layer.
        m_layerWindow->setLayer(LayerShellQt::Window::Layer::LayerOverlay);
    }''',
    '''    else if (event->type() == QEvent::WindowUnblocked && m_layerWindow && m_dropMode)
    {
        // Restore the overlay layer.
        m_layerWindow->setLayer(LayerShellQt::Window::Layer::LayerOverlay);
    }
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    '''    if (m_layerWindow && m_dropMode)
    {
        const QRect desktop = windowHandle()->screen()->availableGeometry();
        int hMargin = desktop.width() * (100 - Properties::Instance()->dropWidth) / 200;
        int vMargin = desktop.height() * (100 - Properties::Instance()->dropHeight) / 100;
        m_layerWindow->setMargins(QMargins(hMargin, 0, hMargin, vMargin));
    }''',
    '''#ifndef ZENOS
    if (m_layerWindow && m_dropMode)
    {
        const QRect desktop = windowHandle()->screen()->availableGeometry();
        int hMargin = desktop.width() * (100 - Properties::Instance()->dropWidth) / 200;
        int vMargin = desktop.height() * (100 - Properties::Instance()->dropHeight) / 100;
        m_layerWindow->setMargins(QMargins(hMargin, 0, hMargin, vMargin));
    }
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    '''    if (m_dropMode)
    {
        if (m_layerWindow)
        {
            return; // done in showEvent
        }''',
    '''    if (m_dropMode)
    {
#ifndef ZENOS
        if (m_layerWindow)
        {
            return; // done in showEvent
        }
#endif''',
)

sub(
    qterm_src,
    'src/mainwindow.cpp',
    '        QProcess::startDetached(QStringLiteral("qterminal"), args);',
    '''#ifdef ZENOS
        QProcess::startDetached(QCoreApplication::applicationFilePath(), args);
#else
        QProcess::startDetached(QStringLiteral("qterminal"), args);
#endif''',
)

sub(
    qterm_src,
    'src/propertiesdialog.cpp',
    '''#include <LayerShellQt/Shell>
#include <LayerShellQt/Window>''',
    '''#ifndef ZENOS
#include <LayerShellQt/Shell>
#include <LayerShellQt/Window>
#endif''',
)

sub(
    qterm_src,
    'src/propertiesdialog.cpp',
    '''    if ((event->type() == QEvent::WindowBlocked || event->type() == QEvent::WindowUnblocked)
        && QGuiApplication::platformName() == QStringLiteral("wayland")
        && windowHandle())''',
    '''#ifndef ZENOS
    if ((event->type() == QEvent::WindowBlocked || event->type() == QEvent::WindowUnblocked)
        && QGuiApplication::platformName() == QStringLiteral("wayland")
        && windowHandle())''',
)

sub(
    qterm_src,
    'src/propertiesdialog.cpp',
    '''                else if (event->type() == QEvent::WindowUnblocked
                         && layershell->layer() == LayerShellQt::Window::Layer::LayerTop)
                {
                    layershell->setLayer(LayerShellQt::Window::Layer::LayerOverlay);
                }
            }
        }
    }''',
    '''                else if (event->type() == QEvent::WindowUnblocked
                         && layershell->layer() == LayerShellQt::Window::Layer::LayerTop)
                {
                    layershell->setLayer(LayerShellQt::Window::Layer::LayerOverlay);
                }
            }
        }
    }
#endif''',
)

sub(
    qtw_src,
    'lib/kpty.cpp',
    '''#include <unistd.h>
#include <grp.h>''',
    '''#include <unistd.h>
#ifndef ZENOS
#include <grp.h>
#endif''',
)

sub(
    qtw_src,
    'lib/kpty.cpp',
    '''#else
# include <utmp.h>''',
    '''#elif !defined(ZENOS)
# include <utmp.h>''',
)

sub(
    qtw_src,
    'lib/kpty.cpp',
    '''    return true;
#endif

    d->ownMaster = true;''',
    '''    return true;
#else

    d->ownMaster = true;''',
) if '#ifdef ZENOS\n    d->ownMaster = true;' in open(os.path.join(qtw_src, 'lib/kpty.cpp'), errors='surrogateescape').read() else sub(
    qtw_src,
    'lib/kpty.cpp',
    '''bool KPty::open()
{
    Q_D(KPty);

    if (d->masterFd >= 0)
        return true;''',
    '''bool KPty::open()
{
    Q_D(KPty);

    if (d->masterFd >= 0)
        return true;

#ifdef ZENOS
    d->ownMaster = true;
    int sfd = -1;
    long ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(68), "D"(&sfd)
                     : "rcx", "r11", "rsi", "rdx", "r10", "r8", "r9", "cc", "memory");
    if (ret < 0 || sfd < 0)
        return false;
    d->masterFd = static_cast<int>(ret);
    d->slaveFd = sfd;
    d->ttyName = QByteArrayLiteral("zenpty");
    fcntl(d->masterFd, F_SETFD, FD_CLOEXEC);
    fcntl(d->slaveFd, F_SETFD, FD_CLOEXEC);
    return true;
#else''',
)

sub(
    qtw_src,
    'lib/kpty.cpp',
    '''    return true;
}

bool KPty::open(int fd)''',
    '''    return true;
#endif
}

bool KPty::open(int fd)''',
)

sub(
    qtw_src,
    'lib/kpty.cpp',
    '''bool KPty::openSlave()
{
    Q_D(KPty);

    if (d->slaveFd >= 0)
\treturn true;''',
    '''bool KPty::openSlave()
{
    Q_D(KPty);

    if (d->slaveFd >= 0)
\treturn true;
#ifdef ZENOS
    return false;
#endif''',
)

sub(
    qtw_src,
    'lib/kpty.cpp',
    '''    closeSlave();
    // don't bother resetting unix98 pty, it will go away after closing master anyway.''',
    '''    closeSlave();
#ifdef ZENOS
    ::close(d->masterFd);
    d->masterFd = -1;
    return;
#endif
    // don't bother resetting unix98 pty, it will go away after closing master anyway.''',
)

sub(
    qtw_src,
    'lib/kpty.cpp',
    '''void KPty::login(const char * user, const char * remotehost)
{
#ifdef HAVE_UTEMPTER''',
    '''void KPty::login(const char * user, const char * remotehost)
{
#ifdef ZENOS
    Q_UNUSED(user);
    Q_UNUSED(remotehost);
    return;
#elif defined(HAVE_UTEMPTER)''',
)

sub(
    qtw_src,
    'lib/kpty.cpp',
    '''void KPty::logout()
{
#ifdef HAVE_UTEMPTER''',
    '''void KPty::logout()
{
#ifdef ZENOS
    return;
#elif defined(HAVE_UTEMPTER)''',
)

sub(
    qtw_src,
    'lib/Session.cpp',
    '''        if ( exec.isEmpty() || !excheck.exists() ) {
            qWarning() << "Neither default shell nor $SHELL is set to a correct path. Fallback to" << defaultShell;
            exec = defaultShell;
        }''',
    '''#ifdef ZENOS
        if ( exec.isEmpty() || !excheck.exists() ) {
            for (const char *cand : {"/bin/ash", "/bin/shell", "/bin/sh"}) {
                const QString path = QLatin1String(cand);
                if (QFile::exists(path)) {
                    exec = path;
                    break;
                }
            }
        }
#endif
        if ( exec.isEmpty() || !excheck.exists() ) {
            qWarning() << "Neither default shell nor $SHELL is set to a correct path. Fallback to" << defaultShell;
            exec = defaultShell;
        }''',
)

sub(
    qtw_src,
    'lib/tools.cpp',
    '''    if (d.exists())
    {
        rval = k.append(QLatin1Char('/'));
        return rval;
    }''',
    '''    if (d.exists())
    {
        rval = k.endsWith(QLatin1Char('/')) ? k : k.append(QLatin1Char('/'));
        return rval;
    }''',
)

sub(
    qtw_src,
    'lib/tools.cpp',
    '''    if (d.exists())
        rval << k.append(QLatin1Char('/'));''',
    '''    if (d.exists())
        rval << (k.endsWith(QLatin1Char('/')) ? k : k.append(QLatin1Char('/')));''',
)

lib_dir = os.path.join(qtw_src, 'lib')

with open(os.path.join(lib_dir, 'qtermwidget_export.h'), 'w') as f:
    f.write(
        '#ifndef QTERMWIDGET_EXPORT_H\n'
        '#define QTERMWIDGET_EXPORT_H\n'
        '#define QTERMWIDGET_EXPORT\n'
        '#define QTERMWIDGET_NO_EXPORT\n'
        '#define QTERMWIDGET_DEPRECATED\n'
        '#define QTERMWIDGET_DEPRECATED_EXPORT QTERMWIDGET_EXPORT\n'
        '#define QTERMWIDGET_DEPRECATED_NO_EXPORT QTERMWIDGET_NO_EXPORT\n'
        '#endif\n'
    )

with open(os.path.join(lib_dir, 'qtermwidget_version.h'), 'w') as f:
    f.write(
        '#ifndef _Q_TERM_WIDGET_VERSION\n'
        '#define _Q_TERM_WIDGET_VERSION\n'
        '#include <QtGlobal>\n'
        '#define QTERMWIDGET_VERSION_MAJOR 2\n'
        '#define QTERMWIDGET_VERSION_MINOR 5\n'
        '#define QTERMWIDGET_VERSION_PATCH 0\n'
        '#define QTERMWIDGET_VERSION QT_VERSION_CHECK(2, 5, 0)\n'
        '#endif\n'
    )

entries = []
for sub_dir, exts in (('color-schemes', ('.colorscheme',)), ('kb-layouts', ('.keytab',))):
    full = os.path.join(lib_dir, sub_dir)
    for name in sorted(os.listdir(full)):
        path = os.path.join(full, name)
        if os.path.isfile(path) and name.endswith(exts):
            entries.append(f'<file alias="{sub_dir}/{name}">{sub_dir}/{name}</file>')

with open(os.path.join(lib_dir, 'qtermwidget.qrc'), 'w') as f:
    f.write('<RCC><qresource prefix="/qtermwidget">\n' + '\n'.join(entries) + '\n</qresource></RCC>\n')
