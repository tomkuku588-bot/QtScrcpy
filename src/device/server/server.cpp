#include <QCoreApplication>
#include <QDebug>
#include <QRandomGenerator>
#include <QtEndian>

#include "server.h"

namespace {
constexpr int kDeviceNameLength = 64;
constexpr int kVideoMetaLength = 16;
constexpr int kReverseTimeoutMs = 5000;
constexpr int kForwardTimeoutMs = 10000;
constexpr int kProbeIntervalMs = 300;
constexpr int kRetryDelayMs = 350;
}

Server::Server(QObject *parent) : QObject(parent)
{
    m_deadline.setSingleShot(true);
    m_deadline.setTimerType(Qt::PreciseTimer);
    m_retryTimer.setSingleShot(true);
    m_probeTimer.setInterval(kProbeIntervalMs);
    connect(&m_deadline, &QTimer::timeout, this, &Server::onTimeout);
    connect(&m_retryTimer, &QTimer::timeout, this, &Server::pushServer);
    connect(&m_probeTimer, &QTimer::timeout, this, &Server::probeForward);
    connect(&m_serverSocket, &QTcpServer::newConnection, this, &Server::acceptConnection);
}

Server::~Server()
{
    stop();
}

bool Server::start(Server::ServerParams params)
{
    if (m_serverStartStep != SSS_NULL || m_retryTimer.isActive())
        return false;
    m_params = params;
    if (m_params.scid < 0)
        m_params.scid = QRandomGenerator::global()->bounded(1, 0x7fffffff);
    m_retried = false;
    m_tunnelForward = !params.useReverse;
    pushServer();
    return true;
}

QString Server::socketName() const
{
    return QString("scrcpy_%1").arg(m_params.scid, 8, 16, QChar('0'));
}

qsc::AdbProcess *Server::beginCommand(SERVER_START_STEP step)
{
    // Isolate callbacks from old commands, in particular the shell killed on retry.
    if (m_process) {
        m_process->disconnect(this);
        m_process->deleteLater();
    }
    m_serverStartStep = step;
    m_deadline.start(step == SSS_PUSH ? 30000 : 10000);
    m_process = new qsc::AdbProcess(this);
    connect(m_process, &qsc::AdbProcess::adbProcessResult, this, &Server::onWorkProcessResult);
    return m_process;
}

void Server::pushServer()
{
    qInfo().noquote() << m_params.serial << tr("Pushing scrcpy-server…");
    beginCommand(SSS_PUSH)->push(m_params.serial, m_params.serverLocalPath, m_params.serverRemotePath);
}

void Server::enableTunnel()
{
    if (!m_tunnelForward) {
        // Reserve the port before issuing adb reverse, including concurrent starts.
        m_serverSocket.setMaxPendingConnections(2);
        if (!m_serverSocket.listen(QHostAddress::LocalHost, m_params.localPort)
            && !m_serverSocket.listen(QHostAddress::LocalHost, 0)) {
            fail(tr("Cannot listen locally. %1").arg(m_serverSocket.errorString()));
            return;
        }
        m_params.localPort = m_serverSocket.serverPort();
        qInfo().noquote() << m_params.serial << tr("Setting up adb reverse on port %1.").arg(m_params.localPort);
        beginCommand(SSS_ENABLE_TUNNEL_REVERSE)->reverse(m_params.serial, socketName(), m_params.localPort);
    } else {
        // Let the ADB server reserve a free port atomically. Never rebind another session.
        qInfo().noquote() << m_params.serial << tr("Setting up adb forward…");
        beginCommand(SSS_ENABLE_TUNNEL_FORWARD)->forward(m_params.serial, 0, socketName());
    }
}

static void removeMapping(const QString &serial, bool forward, quint16 port, const QString &socket)
{
    // Removal must finish even when the device object is already gone.
    auto *adb = new qsc::AdbProcess(QCoreApplication::instance());
    QObject::connect(adb, &qsc::AdbProcess::adbProcessResult, adb, [adb](qsc::AdbProcess::ADB_EXEC_RESULT result) {
        if (result != qsc::AdbProcess::AER_SUCCESS_START)
            adb->deleteLater();
    });
    QTimer::singleShot(10000, adb, &QObject::deleteLater);
    if (forward)
        adb->forwardRemove(serial, port);
    else
        adb->reverseRemove(serial, socket);
}

void Server::disableTunnel()
{
    if (!m_tunnelEnabled)
        return;
    m_tunnelEnabled = false;
    removeMapping(m_params.serial, m_tunnelForward, m_params.localPort, socketName());
}

void Server::execute()
{
    QStringList args;
    args << "shell";
    args << QString("CLASSPATH=%1").arg(m_params.serverRemotePath);
    args << "app_process";

#ifdef SERVER_DEBUGGER
#define SERVER_DEBUGGER_PORT "5005"

    args <<
#ifdef SERVER_DEBUGGER_METHOD_NEW
        /* Android 9 and above */
        "-XjdwpProvider:internal -XjdwpOptions:transport=dt_socket,suspend=y,server=y,address="
#else
        /* Android 8 and below */
        "-agentlib:jdwp=transport=dt_socket,suspend=y,server=y,address="
#endif
        SERVER_DEBUGGER_PORT,
#endif

        args << "/"; // unused;
    args << "com.genymobile.scrcpy.Server";
    args << m_params.serverVersion;

    args << QString("video_bit_rate=%1").arg(QString::number(m_params.bitRate));
    const bool cameraMode = m_params.videoSource == qsc::VIDEO_SOURCE_CAMERA;
    if (cameraMode) {
        args << "video_source=camera";
        if (!m_params.cameraId.isEmpty()) {
            args << QString("camera_id=%1").arg(m_params.cameraId);
        } else {
            args << QString("camera_facing=%1")
                        .arg(m_params.cameraFacing == qsc::CAMERA_FACING_FRONT ? "front" : "back");
        }
    }
    if (!m_params.logLevel.isEmpty()) {
        args << QString("log_level=%1").arg(m_params.logLevel);
    }
    if (m_params.maxSize > 0) {
        args << QString("max_size=%1").arg(QString::number(m_params.maxSize));
    }
    if (m_params.maxFps > 0) {
        args << QString("max_fps=%1").arg(QString::number(m_params.maxFps));
    }

    // capture_orientation=@90
    // 有@表示锁定，没@不锁定
    // 有值表示指定方向，没值表示原始方向
    if (1 == m_params.captureOrientationLock) {
        args << QString("capture_orientation=@%1").arg(m_params.captureOrientation);
    } else if (2 == m_params.captureOrientationLock) {
        args << QString("capture_orientation=@");
    } else {
        args << QString("capture_orientation=%1").arg(m_params.captureOrientation);
    }
    if (m_tunnelForward) {
        args << QString("tunnel_forward=true");
    }
    if (!cameraMode) {
        if (!m_params.crop.isEmpty()) {
            args << QString("crop=%1").arg(m_params.crop);
        }
        if (!m_params.newDisplay.isEmpty()) {
            args << QString("new_display=%1").arg(m_params.newDisplay);
            if (m_params.flexDisplay) {
                args << "flex_display=true";
            }
            if (!m_params.vdDestroyContent) {
                args << "vd_destroy_content=false";
            }
            if (!m_params.vdSystemDecorations) {
                args << "vd_system_decorations=false";
            }
            if (!m_params.displayImePolicy.isEmpty()) {
                args << QString("display_ime_policy=%1").arg(m_params.displayImePolicy);
            }
        } else if (m_params.displayId > 0) {
            args << QString("display_id=%1").arg(m_params.displayId);
        }
    }
    if (!m_params.control) {
        args << QString("control=false");
    }
    // 默认是0，不需要设置
    // args << "display_id=0";
    // 默认是false，不需要设置
    // args << "show_touches=false";
    if (!cameraMode) {
        if (m_params.stayAwake) {
            args << QString("stay_awake=true");
        }
        if (m_params.keepActive) {
            args << "keep_active=true";
        }
    }
    // code option
    // https://github.com/Genymobile/scrcpy/commit/080a4ee3654a9b7e96c8ffe37474b5c21c02852a
    // <https://d.android.com/reference/android/media/MediaFormat>
    if (!m_params.codecOptions.isEmpty()) {
        args << QString("video_codec_options=%1").arg(m_params.codecOptions);
    }
    if (!m_params.codecName.isEmpty()) {
        args << QString("video_encoder=%1").arg(m_params.codecName);
    }
    args << "audio=false";
    // 服务端默认-1，可不传
    if (-1 != m_params.scid) {
        args << QString("scid=%1").arg(m_params.scid, 8, 16, QChar('0'));
    }

    // 默认是false，不需要设置
    // args << "power_off_on_close=false";

    // 下面的参数都用服务端默认值即可，尽量减少参数传递，传参太长导致三星手机报错：stack corruption detected (-fstack-protector)
    /*
    args << "clipboard_autosync=true";    
    args << "downsize_on_error=true";
    args << "cleanup=true";
    args << "power_on=true";
    
    args << "send_device_meta=true";
    args << "send_frame_meta=true";
    args << "send_dummy_byte=true";
    args << "raw_video_stream=false";
    */

#ifdef SERVER_DEBUGGER
    qInfo("Server debugger waiting for a client on device port " SERVER_DEBUGGER_PORT "...");
    // From the computer, run
    //     adb forward tcp:5005 tcp:5005
    // Then, from Android Studio: Run > Debug > Edit configurations...
    // On the left, click on '+', "Remote", with:
    //     Host: localhost
    //     Port: 5005
    // Then click on "Debug"
#endif

    beginCommand(SSS_EXECUTE_SERVER)->execute(m_params.serial, args);
}

bool Server::isReverse()
{
    return !m_tunnelForward;
}

Server::ServerParams Server::getParams()
{
    return m_params;
}

VideoSocket *Server::removeVideoSocket()
{
    VideoSocket *socket = m_videoSocket;
    m_videoSocket = nullptr;
    return socket;
}

QTcpSocket *Server::getControlSocket()
{
    return m_controlSocket;
}

void Server::stop()
{
    const bool settingUp = m_serverStartStep == SSS_ENABLE_TUNNEL_REVERSE || m_serverStartStep == SSS_ENABLE_TUNNEL_FORWARD;
    m_serverStartStep = SSS_NULL;
    m_deadline.stop();
    m_probeTimer.stop();
    m_retryTimer.stop();
    m_serverSocket.close();
    if (m_process) {
        auto *process = m_process;
        m_process = nullptr;
        process->disconnect(this);
        if (settingUp && process->isRuning()) {
            // ADB may have installed the mapping but not reported its port yet.
            // Let this command finish, then remove just its own mapping.
            const auto serial = m_params.serial;
            const auto socket = socketName();
            const bool forward = m_tunnelForward;
            process->setParent(QCoreApplication::instance());
            connect(process, &qsc::AdbProcess::adbProcessResult, process,
                    [process, serial, socket, forward](qsc::AdbProcess::ADB_EXEC_RESULT result) {
                if (result == qsc::AdbProcess::AER_SUCCESS_START)
                    return;
                const auto port = process->getStdOut().trimmed().toUShort();
                if (result == qsc::AdbProcess::AER_SUCCESS_EXEC && (!forward || port))
                    removeMapping(serial, forward, port, socket);
                process->deleteLater();
            });
            QTimer::singleShot(10000, process, &QObject::deleteLater);
        } else {
            if (process->isRuning())
                process->kill();
            process->deleteLater();
        }
    }
    for (QTcpSocket *socket : {static_cast<QTcpSocket *>(m_videoSocket.data()), m_controlSocket.data()}) {
        if (socket) {
            socket->disconnect(this);
            socket->abort();
            socket->deleteLater();
        }
    }
    m_videoSocket = nullptr;
    m_controlSocket = nullptr;
    disableTunnel();
}

void Server::fail(const QString &reason, bool retryable)
{
    if (m_serverStartStep == SSS_NULL || m_serverStartStep == SSS_RUNNING)
        return;

    qWarning().noquote() << m_params.serial << reason;
    const bool switchToForward = !m_tunnelForward && m_serverStartStep != SSS_PUSH;
    stop();
    if (!retryable || m_retried) {
        emit serverStarted(false);
        return;
    }

    m_retried = true;
    if (switchToForward)
        m_tunnelForward = true;
    // Old tunnel removal and Android-side cleanup may still be in flight.
    m_params.scid = QRandomGenerator::global()->bounded(1, 0x7fffffff);
    qInfo().noquote() << m_params.serial << (switchToForward ? tr("Retrying once with adb forward.")
                                                             : tr("Retrying the connection once."));
    m_retryTimer.start(kRetryDelayMs);
}

void Server::onTimeout()
{
    switch (m_serverStartStep) {
    case SSS_PUSH:
        fail(tr("Timed out pushing scrcpy-server."));
        break;
    case SSS_ENABLE_TUNNEL_REVERSE:
    case SSS_ENABLE_TUNNEL_FORWARD:
        fail(tr("Timed out setting up the ADB tunnel."));
        break;
    case SSS_EXECUTE_SERVER:
        fail(tr("Timed out starting adb shell."));
        break;
    case SSS_CONNECTING:
        fail(m_tunnelForward ? tr("Forward handshake timed out after 10 s.")
                             : tr("Reverse handshake timed out after 5 s."));
        break;
    default:
        break;
    }
}

void Server::onWorkProcessResult(qsc::AdbProcess::ADB_EXEC_RESULT result)
{
    if (!m_process || sender() != m_process)
        return;
    if (result == qsc::AdbProcess::AER_SUCCESS_START) {
        if (m_serverStartStep == SSS_EXECUTE_SERVER) {
            m_serverStartStep = SSS_CONNECTING;
            m_deadline.start(m_tunnelForward ? kForwardTimeoutMs : kReverseTimeoutMs);
            qInfo().noquote() << m_params.serial << tr("Waiting for video and control on port %1.").arg(m_params.localPort);
            if (m_tunnelForward)
                m_probeTimer.start();
        }
        return;
    }

    if (m_serverStartStep == SSS_RUNNING) {
        stop();
        emit serverStoped();
        return;
    }
    if (result == qsc::AdbProcess::AER_ERROR_MISSING_BINARY) {
        fail(tr("Could not start ADB. Check the executable path."), false);
        return;
    }

    const bool ok = result == qsc::AdbProcess::AER_SUCCESS_EXEC;
    switch (m_serverStartStep) {
    case SSS_PUSH:
        if (ok)
            enableTunnel();
        else
            fail(tr("Failed to push scrcpy-server."));
        break;
    case SSS_ENABLE_TUNNEL_REVERSE:
    case SSS_ENABLE_TUNNEL_FORWARD:
        if (!ok) {
            fail(m_tunnelForward ? tr("adb forward failed.") : tr("adb reverse failed."));
            return;
        }
        if (m_tunnelForward) {
            const quint16 port = m_process->getStdOut().trimmed().toUShort();
            if (!port) {
                fail(tr("ADB did not return a valid forwarding port."));
                return;
            }
            m_params.localPort = port;
        }
        m_tunnelEnabled = true;
        execute();
        break;
    case SSS_EXECUTE_SERVER:
    case SSS_CONNECTING:
        fail(tr("The device server exited before the handshake completed."));
        break;
    default:
        break;
    }
}

void Server::acceptConnection()
{
    auto *socket = static_cast<VideoSocket *>(m_serverSocket.nextPendingConnection());
    if (!socket)
        return;
    if (m_serverStartStep != SSS_CONNECTING || m_tunnelForward || m_controlSocket) {
        socket->deleteLater();
        return;
    }
    if (!m_videoSocket) {
        m_videoSocket = socket;
        connect(socket, &QTcpSocket::readyRead, this, &Server::finishHandshake, Qt::QueuedConnection);
    } else {
        m_controlSocket = socket;
        m_serverSocket.close();
    }
    watchSocket(socket);
    finishHandshake();
}

void Server::watchSocket(QTcpSocket *socket)
{
    connect(socket, &QTcpSocket::stateChanged, this, [this, socket](QAbstractSocket::SocketState state) {
        if (state != QAbstractSocket::UnconnectedState || m_serverStartStep != SSS_CONNECTING)
            return;
        // ADB accepts local connections before the Android listener exists.
        if (m_tunnelForward && socket == m_videoSocket && !m_controlSocket) {
            m_videoSocket = nullptr;
            socket->disconnect(this);
            socket->deleteLater();
            return;
        }
        fail(tr("A socket closed during the handshake."));
    });
}

void Server::probeForward()
{
    if (m_videoSocket || m_serverStartStep != SSS_CONNECTING)
        return;
    m_videoSocket = new VideoSocket();
    watchSocket(m_videoSocket);
    connect(m_videoSocket, &QTcpSocket::readyRead, this, &Server::finishHandshake, Qt::QueuedConnection);
    m_videoSocket->connectToHost(QHostAddress::LocalHost, m_params.localPort);
}

void Server::finishHandshake()
{
    if (m_serverStartStep != SSS_CONNECTING || !m_videoSocket)
        return;
    if (m_tunnelForward && !m_controlSocket) {
        // scrcpy 4.1 sends one dummy byte on the first socket only. Wait for
        // it before opening control, so a failed probe cannot swap the streams.
        if (!m_videoSocket->bytesAvailable())
            return;
        if (m_videoSocket->read(1) != QByteArray(1, '\0')) {
            fail(tr("Unexpected response from the video socket."));
            return;
        }
        m_probeTimer.stop();
        m_controlSocket = new QTcpSocket();
        watchSocket(m_controlSocket);
        connect(m_controlSocket, &QTcpSocket::connected, this, &Server::finishHandshake);
        m_controlSocket->connectToHost(QHostAddress::LocalHost, m_params.localPort);
        return;
    }

    constexpr int headerSize = kDeviceNameLength + kVideoMetaLength;
    if (!m_controlSocket || m_controlSocket->state() != QAbstractSocket::ConnectedState
        || m_videoSocket->bytesAvailable() < headerSize)
        return;

    // Both sockets may arrive before the video header, or in the same event
    // loop iteration. Leave the actual frames buffered for the decoder.
    const QByteArray header = m_videoSocket->read(headerSize);
    const QString name = QString::fromUtf8(header.left(kDeviceNameLength).constData());
    const char *meta = header.constData() + kDeviceNameLength;
    const QSize size(qFromBigEndian<qint32>(meta + 8), qFromBigEndian<qint32>(meta + 12));
    if (size.isEmpty()) {
        fail(tr("Invalid video dimensions in the device response."));
        return;
    }
    m_serverStartStep = SSS_RUNNING;
    m_deadline.stop();
    m_videoSocket->disconnect(this);
    m_controlSocket->disconnect(this);
    disableTunnel();
    emit serverStarted(true, name, size);
}
