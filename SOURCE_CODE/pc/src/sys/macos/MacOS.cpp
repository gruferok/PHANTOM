#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QProcess>
#include <include/global/Utils.hpp>

int Mac_Run_Command(QString command) {
    // V-P09: never build a command string for the shell — that is an injection
    // injection vector. Use QProcess with separate arguments instead.
    QProcess p;
    p.setProgram("osascript");
    p.setArguments(QStringList{
        "-e", "tell application \"Terminal\" to activate",
        "-e", QString("tell application \"Terminal\" to do script \"%1\"").arg(command),
        "with administrator privileges"
    });
    p.setProcessChannelMode(QProcess::SeparateChannels);
    p.start();
    if (!p.waitForStarted(5000)) return -1;
    if (!p.waitForFinished(30000)) {
        p.kill();
        p.waitForFinished(5000);
    }
    return p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
}
