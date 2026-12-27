#include <QtWidgets>

bool zenDialog(int &result)
{
    const QStringList args = QCoreApplication::arguments();
    const QStringList modes{"--open", "--save", "--folder", "--message", "--confirm", "--input"};
    int mode = -1;
    QHash<QString, QString> opt;
    for (int i = 1; i < args.size(); ++i) {
        if (modes.contains(args[i]))
            mode = modes.indexOf(args[i]);
        else if (args[i].startsWith("--") && i + 1 < args.size()) {
            opt[args[i]] = args[i + 1];
            ++i;
        }
    }
    if (mode < 0)
        return false;

    const QString title = opt.value("--title", "Files");
    QString value;
    bool accepted = false;

    if (mode <= 2) {
        QFileDialog d(nullptr, title, opt.value("--dir", "/"));
        d.setOption(QFileDialog::DontUseNativeDialog);
        d.setFileMode(mode == 0 ? QFileDialog::ExistingFile
                                : mode == 1 ? QFileDialog::AnyFile : QFileDialog::Directory);
        if (mode == 1)
            d.setAcceptMode(QFileDialog::AcceptSave);
        if (mode == 2)
            d.setOption(QFileDialog::ShowDirsOnly);
        const QStringList ext = opt.value("--filter").split(';', Qt::SkipEmptyParts);
        if (!ext.isEmpty()) {
            d.setNameFilters({"Supported files (*" + ext.join(" *") + ")", "All files (*)"});
            if (mode == 1 && ext.size() == 1)
                d.setDefaultSuffix(ext.first().mid(1));
        }
        if (opt.contains("--name"))
            d.selectFile(opt.value("--name"));
        d.resize(720, 480);
        accepted = d.exec() == QDialog::Accepted && !d.selectedFiles().isEmpty();
        if (accepted)
            value = d.selectedFiles().first();
    } else if (mode == 5) {
        value = QInputDialog::getText(nullptr, title, opt.value("--text"), QLineEdit::Normal,
                                      opt.value("--name"), &accepted);
    } else {
        QMessageBox box(QMessageBox::NoIcon, title, opt.value("--text"),
                        mode == 3 ? QMessageBox::Ok : QMessageBox::Yes | QMessageBox::No);
        const int r = box.exec();
        accepted = r == QMessageBox::Ok || r == QMessageBox::Yes;
        value = "ok";
    }

    result = 0;
    if (accepted && opt.contains("--out")) {
        QFile out(opt.value("--out"));
        const QByteArray data = value.toUtf8();
        if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size())
            result = 1;
    }
    return true;
}
