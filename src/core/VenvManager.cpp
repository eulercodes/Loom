#include "VenvManager.h"
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>

namespace loom {

VenvManager::VenvManager(QObject *parent) : QObject(parent)
{
    // LOOM_ENV_DIR wins over the saved choice: handy for CI, scripts and portable setups
    m_envDir = qEnvironmentVariableIsSet("LOOM_ENV_DIR") ? qEnvironmentVariable("LOOM_ENV_DIR")
                                                          : QSettings().value("env/dir", defaultEnvDir()).toString();
}

QString VenvManager::defaultEnvDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/envs/default";
}

void VenvManager::setEnvDir(const QString &dir)
{
    m_envDir = QDir::cleanPath(dir);
    QSettings().setValue("env/dir", m_envDir);
}

QString VenvManager::python() const
{
#ifdef Q_OS_WIN
    return m_envDir + "/Scripts/python.exe";
#else
    return m_envDir + "/bin/python";
#endif
}

bool VenvManager::exists() const { return QFileInfo::exists(python()); }

QStringList VenvManager::findBasePythons()
{
    QStringList found;
    for (const char *n : {"python3", "python", "py"}) {
        const QString p = QStandardPaths::findExecutable(n);
        if (!p.isEmpty() && !p.contains("WindowsApps") && !found.contains(p))
            found << p;
    }
    return found;
}

QString VenvManager::importNameFor(const QString &pipName)
{
    static const QHash<QString, QString> alias = {
        {"scikit-learn", "sklearn"}, {"pillow", "PIL"}, {"opencv-python", "cv2"},
        {"opencv-python-headless", "cv2"}, {"pyyaml", "yaml"}, {"scikit-image", "skimage"},
        {"beautifulsoup4", "bs4"}, {"torch", "torch"}, {"pytorch-lightning", "pytorch_lightning"},
    };
    const QString n = pipName.section(QRegularExpression("[=<>!~\\[ ]"), 0, 0).trimmed().toLower();
    QString fallback = n;
    fallback.replace('-', '_');
    return alias.value(n, fallback);
}

void VenvManager::start(const QString &program, const QStringList &args, const QString &tag)
{
    if (busy()) {
        emit output("Another task is still running.\n");
        return;
    }
    delete m_proc;
    m_proc = new QProcess(this);
    m_tag = tag;
    m_stdout.clear();
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_proc, &QProcess::readyRead, this, [this] {
        const QByteArray d = m_proc->readAll();
        if (m_tag == "list")
            m_stdout += d;
        else
            emit output(QString::fromLocal8Bit(d));
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            emit output("Could not start the process.\n");
            emit finished(false, m_tag);
        }
    });
    connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus st) {
        const bool ok = code == 0 && st == QProcess::NormalExit;
        if (m_tag == "list" && ok) {
            QVector<QPair<QString, QString>> pkgs;
            const int start = m_stdout.indexOf('[');
            const auto doc = QJsonDocument::fromJson(m_stdout.mid(start < 0 ? 0 : start));
            for (const auto &v : doc.array())
                pkgs.push_back({v.toObject()["name"].toString(), v.toObject()["version"].toString()});
            emit packagesListed(pkgs);
        }
        emit finished(ok, m_tag);
    });
    emit output(QString("$ %1 %2\n").arg(program, args.join(' ')));
    m_proc->start(program, args);
}

void VenvManager::create(const QString &basePython)
{
    QDir().mkpath(QFileInfo(m_envDir).absolutePath());
    QStringList args;
    if (QFileInfo(basePython).completeBaseName().toLower() == "py")
        args << "-3";
    args << "-m" << "venv" << m_envDir;
    start(basePython, args, "create");
}

void VenvManager::pipInstall(const QStringList &packages)
{
    if (!exists()) {
        emit output("Create the environment first.\n");
        emit finished(false, "install");
        return;
    }
    QStringList args{"-m", "pip", "install", "--disable-pip-version-check"};
    args << packages;
    start(python(), args, "install");
}

void VenvManager::pipList()
{
    if (!exists())
        return;
    start(python(), {"-m", "pip", "list", "--format=json", "--disable-pip-version-check"}, "list");
}

void VenvManager::cancel()
{
    if (busy())
        m_proc->kill();
}

} // namespace loom
