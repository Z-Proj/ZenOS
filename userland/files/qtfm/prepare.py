import os, re, shutil, sys

src, icons = sys.argv[1], sys.argv[2]
here = os.path.dirname(os.path.abspath(__file__))


def sub(rel, old, new):
    p = os.path.join(src, rel)
    s = open(p).read()
    if new in s:
        return
    assert old in s, (rel, old)
    open(p, 'w').write(s.replace(old, new))


sub('libfm/propertiesdlg.cpp', 'QRegExp input(', 'QRegularExpression input(')
sub('libfm/propertiesdlg.cpp', 'QRegExpValidator(', 'QRegularExpressionValidator(')
sub('libfm/common.cpp', '#include <QRegExp>', '#include <QRegularExpression>')
sub('libfm/common.cpp', 'QRegExp("/[.*]x[.*]/")', 'QRegularExpression("/[.*]x[.*]/")')
sub('libfm/common.cpp', 'QIcon::setThemeName(temp);', 'QIcon::setThemeName("Fluent");')
sub('fm/src/main.cpp', 'QApplication app(argc, argv);',
    'QApplication app(argc, argv);\n    app.setStyle("Fusion");\n    QFile qss(":/zen/win11.qss");\n    if (qss.open(QIODevice::ReadOnly)) app.setStyleSheet(qss.readAll());')
sub('libfm/mimeutils.cpp', 'qDebug() << "openInApp without app";', '''qDebug() << "openInApp without app";
#ifdef ZENOS
  {
    const QString path = file.absoluteFilePath(), ext = file.suffix().toLower();
    QString app = "/bin/typer";
    QStringList args(path);
    if (QStringList{"png", "jpg", "jpeg", "bmp", "gif", "tga", "psd", "hdr", "ppm", "pgm"}.contains(ext)) app = "/bin/glance";
    else if (ext == "pdf") app = "/bin/mupdf";
    else if (QStringList{"mp3", "ogg", "wav", "flac", "mp4", "mkv", "avi", "webm"}.contains(ext)) app = "/bin/mpv";
    else if (ext == "html" || ext == "htm" || ext == "svg") { app = "/bin/netsurf"; args = QStringList("file://" + path); }
    else if (ext == "wad") { app = "/bin/doom"; args = QStringList{"-iwad", path}; }
    QFile probe(path);
    if (probe.open(QIODevice::ReadOnly) && probe.read(4) == QByteArray("\\177ELF")) { app = path; args.clear(); }
    QProcess::startDetached(app, args);
    return;
  }
#endif''')

sub('fm/src/main.cpp', 'int main(int argc', 'bool zenDialog(int &result);\n\nint main(int argc')
sub('fm/src/main.cpp', 'MainWindow mainWin;',
    'int zenResult = 0;\n  if (zenDialog(zenResult)) return zenResult;\n\n  MainWindow mainWin;')

for d in ('libfm', 'fm/src'):
    for f in os.listdir(os.path.join(src, d)):
        p = os.path.join(src, d, f)
        if not f.endswith(('.cpp', '.h')):
            continue
        s = open(p, errors='surrogateescape').read()
        t = s.replace('QString::SkipEmptyParts', 'Qt::SkipEmptyParts')
        t = re.sub(r'QtConcurrent::run\(\s*(\w+)\s*,\s*(&[\w:]+)', r'QtConcurrent::run(\2, \1', t)
        if f.endswith('.h') and '#pragma once' not in t and not re.search(r'#ifndef \w+\s+#define', t):
            t = '#pragma once\n' + t
        for a, b in (('SIGNAL(mapped(QString))', 'SIGNAL(mappedString(QString))'),
                     ('connect(pathEdit, SIGNAL(activated(QString))', 'connect(pathEdit, SIGNAL(textActivated(QString))'),
                     ('Qt::MidButton', 'Qt::MiddleButton'), ('setFilterRegExp(', 'setFilterRegularExpression('),
                     ('QString(count)', 'QString(QChar(count))'), ('openInApp(filePath, ""', 'openInApp(QFileInfo(filePath), ""'),
                     ('curIndex = modelList->filePath(modelView->mapToSource(listSelectionModel->currentIndex()));',
                      'curIndex = QFileInfo(modelList->filePath(modelView->mapToSource(listSelectionModel->currentIndex())));'),
                     ('QString(i), defActions', 'QString(QChar(i)), defActions'),
                     ('curIndex = pathEdit->itemText(0);', 'curIndex = QFileInfo(pathEdit->itemText(0));'),
                     ('curIndex = bookmarksList->currentIndex().data(BOOKMARK_PATH).toString();',
                      'curIndex = QFileInfo(bookmarksList->currentIndex().data(BOOKMARK_PATH).toString());'),
                     ('toString(Qt::SystemLocaleShortDate)', 'toString("yyyy-MM-dd hh:mm")'),
                     ('toString(Qt::LocalDate)', 'toString("yyyy-MM-dd hh:mm")'),
                     ('"",  Q_NULLPTR, QDir::Files', '"", QDir::Name, QDir::Files'),
                     ('QFileInfo file = url.path();', 'QFileInfo file(url.path());'),
                     ('Qt::AlignRight + Qt::AlignVCenter', 'int(Qt::AlignRight | Qt::AlignVCenter)'),
                     ('if(!index.isValid()) return Q_NULLPTR;', 'if(!index.isValid()) return Qt::NoItemFlags;'),
                     ('QPainter::HighQualityAntialiasing', 'QPainter::Antialiasing'),
                     ('addRoundRect(frame, 15, 15)', 'addRoundedRect(frame, 6, 6)'),
                     ('QTime  *remainingTimer;', 'QElapsedTimer  *remainingTimer;'),
                     ('new QTime();', 'new QElapsedTimer();'),
                     ('layout->setMargin(6)', 'layout->setContentsMargins(6, 6, 6, 6)'),
                     ('filterRegExp().isEmpty()', 'filterRegularExpression().pattern().isEmpty()'),
                     ('QHashIterator<QString, QAction*>', 'QMultiHashIterator<QString, QAction*>'),
                     ('QHashIterator<QString, QMenu*>', 'QMultiHashIterator<QString, QMenu*>')):
            t = t.replace(a, b)
        if f == 'progressdlg.h':
            t = t.replace('#pragma once\n', '#pragma once\n#include <QElapsedTimer>\n')
            if '<QElapsedTimer>' not in t:
                t = '#include <QElapsedTimer>\n' + t
        if t != s:
            open(p, 'w', errors='surrogateescape').write(t)

names = set()
sub('fm/src/main.cpp', 'int main(int argc', 'bool zenDialog(int &result);\n\nint main(int argc')
sub('fm/src/main.cpp', 'MainWindow mainWin;',
    'int zenResult = 0;\n  if (zenDialog(zenResult)) return zenResult;\n\n  MainWindow mainWin;')

for d in ('libfm', 'fm/src'):
    for f in os.listdir(os.path.join(src, d)):
        if f.endswith(('.cpp', '.h')):
            names |= set(re.findall(r'fromTheme\("([a-z0-9-]+[a-z0-9])"', open(os.path.join(src, d, f)).read()))
names |= set('''folder folder-documents folder-download folder-music folder-pictures folder-videos user-home user-desktop
inode-directory text-plain text-x-csrc text-x-chdr application-pdf application-zip image-png image-jpeg audio-mpeg video-mp4'''.split())

found = {}
for top in ('src', 'links'):
    for root, _, files in os.walk(os.path.join(icons, top)):
        for f in files:
            if f.endswith('.svg'):
                found.setdefault(f[:-4], []).append(os.path.join(root, f))


def rank(p):
    order = ['scalable', '32', '24', '22', '16', 'symbolic']
    return next((i for i, o in enumerate(order) if o in p.split(os.sep)), 9)


def resolve(name, depth=0):
    for p in sorted(found.get(name, []), key=rank):
        if not os.path.islink(p):
            return p
        if depth < 5:
            r = resolve(os.path.basename(os.readlink(p))[:-4], depth + 1)
            if r:
                return r


out = os.path.join(src, 'zen')
theme = os.path.join(out, 'Fluent', 'scalable')
os.makedirs(theme, exist_ok=True)
entries, missing = ['<file>icons/Fluent/index.theme</file>'], []
for n in sorted(names):
    p = resolve(n)
    if not p:
        missing.append(n)
        continue
    shutil.copyfile(p, os.path.join(theme, n + '.svg'))
    entries.append(f'<file alias="icons/Fluent/scalable/{n}.svg">Fluent/scalable/{n}.svg</file>')
entries[0] = '<file alias="icons/Fluent/index.theme">Fluent/index.theme</file>'
open(os.path.join(out, 'Fluent', 'index.theme'), 'w').write(
    '[Icon Theme]\nName=Fluent\nDirectories=scalable\n\n[scalable]\nSize=32\nMinSize=8\nMaxSize=256\nType=Scalable\n')
shutil.copyfile(os.path.join(here, 'win11.qss'), os.path.join(out, 'win11.qss'))
entries.append('<file alias="zen/win11.qss">win11.qss</file>')
open(os.path.join(out, 'zen.qrc'), 'w').write('<RCC><qresource prefix="/">\n' + '\n'.join(entries) + '\n</qresource></RCC>\n')
print('missing icons:', ' '.join(missing) or 'none')
