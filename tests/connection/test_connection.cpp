#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QPushButton>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>
#include <QTextEdit>
#include <QThread>
#include <QtEndian>
#include <cstdio>

#include "dialog.h"
#include "server.h"

namespace {
QString tracePath(const QString &serial)
{
    return qEnvironmentVariable("QTSCRCPY_CONFIG_PATH") + "/" + serial + ".log";
}

QByteArray trace(const QString &serial)
{
    QFile file(tracePath(serial));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Run this executable as a private ADB fixture. Only the test process opens
// loopback sockets. There are no requests to a real ADB daemon or phone.
int stubAdb(const QStringList &args)
{
    if (args.value(0) == "devices") {
        std::printf("List of devices attached\n");
        for (const auto &serial : qgetenv("TEST_DEVICES").split(','))
            std::printf("%s\tdevice\n", serial.constData());
        return 0;
    }
    const QString serial = args.value(1);
    const QStringList command = args.mid(2);
    QFile file(tracePath(serial));
    if (!file.open(QIODevice::Append))
        return 2;
    file.write(command.join(' ').toUtf8() + '\n');
    file.close();
    if (command.value(0) == "shell") {
        if (serial == "exit")
            return 1;
        QThread::sleep(25);
    }
    if (command.value(0) == "forward" && command.value(1) == "tcp:0") {
        if (serial == "cancel")
            QThread::msleep(500);
        std::printf("%s\n", qgetenv("TEST_FORWARD_PORT").constData());
    }
    return 0;
}

Server::ServerParams params(const QString &serial)
{
    Server::ServerParams p;
    p.serial = serial;
    p.serverLocalPath = "scrcpy-server";
    return p;
}

QByteArray header()
{
    QByteArray bytes(80, '\0');
    bytes.replace(0, 4, "Test");
    bytes.replace(64, 4, "h264");
    qToBigEndian<quint32>(720, bytes.data() + 72);
    qToBigEndian<quint32>(1280, bytes.data() + 76);
    return bytes;
}
} // namespace

class ConnectionTests : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        qputenv("TEST_FORWARD_PORT", "29999");
        qputenv("TEST_DEVICES", "alpha,beta");
    }

    void refreshAndDuplicateClicks()
    {
        Dialog dialog;
        auto *list = dialog.findChild<QListWidget *>("connectedPhoneList");
        auto *box = dialog.findChild<QComboBox *>("serialBox");
        auto *start = dialog.findChild<QPushButton *>("startServerBtn");
        auto *refresh = dialog.findChild<QPushButton *>("updateDevice");
        auto *stop = dialog.findChild<QPushButton *>("stopServerBtn");
        QVERIFY(list && box && start && refresh && stop);
        QTRY_COMPARE(list->count(), 2);
        box->setCurrentIndex(1);
        list->setCurrentRow(1);
        QSignalSpy resets(list->model(), &QAbstractItemModel::modelReset);
        QSignalSpy logs(dialog.findChild<QTextEdit *>("outEdit"), &QTextEdit::textChanged);
        refresh->click();
        QTRY_VERIFY(logs.count() > 0);
        QTest::qWait(250);
        QCOMPARE(resets.count(), 0);
        QCOMPARE(box->currentText(), QString("beta"));

        qputenv("TEST_DEVICES", "beta,alpha,gamma");
        refresh->click();
        QTRY_COMPARE(box->count(), 3);
        QCOMPARE(box->currentText(), QString("beta"));
        QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(), QString("beta"));
        list->setCurrentRow(1);
        list->itemDoubleClicked(list->item(0));
        QCOMPARE(box->currentText(), QString("beta"));
        QVERIFY(!start->isEnabled());
        list->itemDoubleClicked(list->item(0));
        auto &manager = qsc::IDeviceManage::getInstance();
        QVERIFY(manager.getDevice("beta"));
        QVERIFY(!manager.getDevice("alpha"));
        QTRY_VERIFY(trace("beta").contains("shell "));
        QCOMPARE(trace("beta").count("push "), 1);
        stop->click();
        QVERIFY(!manager.getDevice("beta"));
        QVERIFY(start->isEnabled());
        start->click();
        QVERIFY(manager.getDevice("beta"));
        stop->click(); // Cancel even before Device's deferred start.
        QVERIFY(!manager.getDevice("beta"));
        QTest::qWait(450);
        QCOMPARE(trace("beta").count("push "), 1);
    }

    void slowReverseAndConcurrentStarts()
    {
        Server first, second;
        QSignalSpy started(&first, &Server::serverStarted);
        QVERIFY(first.start(params("slow")));
        QVERIFY(second.start(params("other")));
        QTRY_VERIFY(trace("slow").contains("shell ") && trace("other").contains("shell "));
        QVERIFY(first.getParams().localPort != second.getParams().localPort);
        QTest::qWait(1250);
        QVERIFY(first.isReverse());
        QCOMPARE(started.count(), 0);

        QTcpSocket video, control;
        video.connectToHost(QHostAddress::LocalHost, first.getParams().localPort);
        QTRY_COMPARE(video.state(), QAbstractSocket::ConnectedState);
        video.write(header().left(24));
        control.connectToHost(QHostAddress::LocalHost, first.getParams().localPort);
        QTRY_COMPARE(control.state(), QAbstractSocket::ConnectedState);
        QTest::qWait(60);
        QCOMPARE(started.count(), 0);
        video.write(header().mid(24) + "frame");
        QTRY_COMPARE(started.count(), 1);
        QVERIFY(started.first().at(0).toBool());
        QCOMPARE(started.first().at(1).toString(), QString("Test"));
        QCOMPARE(started.first().at(2).toSize(), QSize(720, 1280));
        QScopedPointer<VideoSocket> stream(first.removeVideoSocket());
        QCOMPARE(stream->readAll(), QByteArray("frame"));
        first.stop();
        second.stop();
        QTRY_VERIFY(trace("slow").contains("reverse --remove") && trace("other").contains("reverse --remove"));
    }

    void timeoutSwitchesToForward()
    {
        QTcpServer tunnel;
        QVERIFY(tunnel.listen(QHostAddress::LocalHost, 0));
        qputenv("TEST_FORWARD_PORT", QByteArray::number(tunnel.serverPort()));
        Server server;
        QSignalSpy started(&server, &Server::serverStarted);
        QElapsedTimer elapsed;
        elapsed.start();
        QVERIFY(server.start(params("timeout")));
        QTRY_VERIFY_WITH_TIMEOUT(tunnel.hasPendingConnections(), 9500);
        QVERIFY(elapsed.elapsed() >= 5000);
        QVERIFY(!server.isReverse());
        QVERIFY(trace("timeout").contains("reverse --remove"));
        QVERIFY(trace("timeout").contains("tunnel_forward=true"));
        QCOMPARE(trace("timeout").count("push "), 2);
        tunnel.nextPendingConnection()->abort(); // Android is not listening yet.
        QTRY_VERIFY(tunnel.hasPendingConnections());
        auto *video = tunnel.nextPendingConnection();
        video->write(QByteArray(1, '\0'));
        QTRY_VERIFY(tunnel.hasPendingConnections());
        auto *control = tunnel.nextPendingConnection();
        control->write("ack");
        video->write(header());
        QTRY_COMPARE(started.count(), 1);
        QVERIFY(started.first().first().toBool());
        QTRY_VERIFY(server.getControlSocket()->bytesAvailable() >= 3);
        QCOMPARE(server.getControlSocket()->readAll(), QByteArray("ack"));
        QTRY_VERIFY(trace("timeout").contains("forward --remove tcp:" + QByteArray::number(tunnel.serverPort())));
        server.stop();
    }

    void cancelDuringForwardSetup()
    {
        Server server;
        QSignalSpy started(&server, &Server::serverStarted);
        auto p = params("cancel");
        p.useReverse = false;
        QVERIFY(server.start(p));
        QTRY_VERIFY(trace("cancel").contains("forward tcp:0"));
        server.stop();
        QTRY_VERIFY(trace("cancel").contains("forward --remove tcp:29999"));
        QVERIFY(!trace("cancel").contains("shell "));
        QCOMPARE(started.count(), 0);
    }

    void earlyExitReleasesDevice()
    {
        auto &manager = qsc::IDeviceManage::getInstance();
        qsc::DeviceParams p;
        p.serial = "exit";
        p.serverLocalPath = "scrcpy-server";
        QSignalSpy done(&manager, &qsc::IDeviceManage::deviceConnected);
        QVERIFY(manager.connectDevice(p));
        QVERIFY(!manager.connectDevice(p));
        QTRY_COMPARE(done.count(), 1);
        QVERIFY(!done.first().first().toBool());
        QVERIFY(!manager.getDevice(p.serial));
        QCOMPARE(trace("exit").count("push "), 2);
        QVERIFY(manager.connectDevice(p));
        manager.disconnectAllDevice();
        QVERIFY(!manager.getDevice(p.serial));
        QTest::qWait(500);
        QCOMPARE(done.count(), 1);
        QCOMPARE(trace("exit").count("push "), 2);
    }
};

int main(int argc, char **argv)
{
    if (argc > 1 && (QByteArray(argv[1]) == "-s" || QByteArray(argv[1]) == "devices")) {
        QCoreApplication app(argc, argv);
        return stubAdb(app.arguments().mid(1));
    }
    QApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid())
        return 2;
    qputenv("QTSCRCPY_CONFIG_PATH", dir.path().toLocal8Bit());
    qputenv("QTSCRCPY_KEYMAP_PATH", dir.path().toLocal8Bit());
    qputenv("QTSCRCPY_ADB_PATH", app.applicationFilePath().toLocal8Bit());
    ConnectionTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "test_connection.moc"
