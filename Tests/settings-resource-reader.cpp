#include <QCoreApplication>
#include <QFile>
#include <cstdio>

// Linked to the resource object produced by the actual outer Make build.
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 2)
        return 2;
    QFile resource(QString::fromLocal8Bit(argv[1]));
    if (!resource.open(QIODevice::ReadOnly))
        return 1;
    const QByteArray bytes = resource.readAll();
    return std::fwrite(bytes.constData(), 1, bytes.size(), stdout) == size_t(bytes.size()) ? 0 : 1;
}
