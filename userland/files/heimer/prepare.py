import os
import sys

src = sys.argv[1]

def write(rel, content):
    p = os.path.join(src, rel)
    with open(p, 'w', encoding='utf-8') as f:
        f.write(content)

def sub(rel, old, new):
    p = os.path.join(src, rel)
    with open(p, 'r', encoding='utf-8') as f:
        data = f.read()
    assert old in data, f'pattern not found in {rel}: {old!r}'
    with open(p, 'w', encoding='utf-8') as f:
        f.write(data.replace(old, new, 1))

write('src/infra/version_checker.cpp', '''#include "version_checker.hpp"

VersionChecker::VersionChecker(QObject * parent)
  : QObject { parent }
{
}

void VersionChecker::checkForNewReleases()
{
}
''')

sub('src/main.cpp',
    '#ifdef Q_OS_WIN32\n    QSettings::setDefaultFormat(QSettings::IniFormat);\n#endif',
    '#if defined(Q_OS_WIN32) || defined(ZENOS)\n    QSettings::setDefaultFormat(QSettings::IniFormat);\n#endif')
