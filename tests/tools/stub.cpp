// Standalone, deterministic process fixture. Never starts ADB or accesses a network.
#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QThread>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QStringList args = app.arguments().mid(1);
    const QString serial = args.value(0) == "-t"   ? (args.value(1) == "9"   ? "192.0.2.19:5555"
                                                      : args.value(1) == "2" ? "beta"
                                                                             : "alpha")
                           : args.value(0) == "-s" ? args.value(1)
                                                   : QString();
    if (!serial.isEmpty())
        args = args.mid(2);
    const QString cmd = args.join(' ');
    const auto dir = qEnvironmentVariable("QTSCRCPY_CONFIG_PATH");
    QSettings data(dir + "/stub.ini", QSettings::IniFormat);
    const auto key = serial + "/" + args.value(3) + "/" + args.value(4);
    if (cmd.startsWith("devices")) {
        printf(
            "List of devices attached\nalpha\tdevice model:Pixel_8 transport_id:%d\nbeta\t%s model:Xiaomi_14 transport_id:2\nother\tunauthorized\n",
            qEnvironmentVariableIsSet("TEST_REPLACED") ? 3 : 1,
            qEnvironmentVariableIsSet("TEST_OFFLINE") ? "offline" : "device");
        if (data.value("wireless").toBool())
            printf("192.0.2.19:5555\tdevice model:Test_Device transport_id:9\n");
    } else if (cmd == "connect 192.0.2.19:5555") {
        data.setValue("wireless", true);
        printf("connected to 192.0.2.19:5555\n");
    } else if (cmd.endsWith("# qsc:list")) {
        if (qEnvironmentVariableIsSet("TEST_SLOW_FILES"))
            QThread::msleep(2000);
        static const char entries[] = "./Download\0./DCIM\0./Documents\0./Movies\0./Music\0./Pictures\0./设备清单.csv\0\0"
                                      "41f9 0 1796990400 1 27\n41f9 0 1796600400 2 27\n41f9 0 1795990400 3 27\n"
                                      "41f9 0 1796990456 4 27\n41f9 0 1796090400 5 27\n41f9 0 1796090400 6 27\n"
                                      "81a4 4096 1796990400 7 27\nQSCEND\0";
        fwrite(entries, 1, sizeof(entries) - 1, stdout);
    } else if (cmd.contains("__qsc_audit__")) {
        if (qEnvironmentVariableIsSet("TEST_SLOW"))
            QThread::msleep(3500);
        const bool beta = serial == "beta";
        printf("__qsc_audit__\n");
        if (qEnvironmentVariableIsSet("TEST_PARTIAL"))
            return 0;
        if (qEnvironmentVariableIsSet("TEST_SAME_DEVICE") && !beta)
            printf("boot=8a023012-a240-4157-9a54-64bcfd402112\n");
        if (cmd.contains("dumpsys battery"))
            printf(
                "level: %d\nscale: 100\ntemperature: %d\nMemTotal: 4194304 kB\nMemAvailable: 524288 kB\n"
                "/dev/block/test 16777216 8388608 8388608 50%% /data\n",
                beta ? 15 : 83,
                beta ? 468 : 304);
        if (cmd.contains("ntp_server"))
            printf(
                "ntp=%s\nautomatic=%d\nzone=Asia/Shanghai\nclock=%lld\n",
                data.value(serial + "/global/ntp_server", beta ? "time.example.org" : "ntp.aliyun.com").toString().toUtf8().constData(),
                data.value(serial + "/global/auto_time", beta ? 0 : 1).toInt(),
                static_cast<long long>(QDateTime::currentSecsSinceEpoch() + (beta ? 93 : 1)));
        if (cmd.contains("screen_brightness"))
            printf("brightness=128\ntimeout=60000\nwindow=1.0\ntransition=1.0\nanimator=1.0\nproxy=null\n");
        if (cmd.contains("__network_ok__"))
            printf("1: wlan0 inet 192.0.2.8/24 scope global wlan0\n__network_ok__\n");
        if (cmd.contains("__installed__")) {
            printf("__installed__\npackage:android\npackage:com.example.helper\npackage:com.example.helper.audio\n__installed_ok__\n"
                   "__enabled__\npackage:android\npackage:com.example.helper.audio\n");
            if (!beta)
                printf("package:com.example.helper\n");
            printf("__enabled_ok__\n__version__\nversionCode=%s minSdk=21\n", beta ? "99" : "110");
        }
        printf("__qsc_done__\n");
    } else if (cmd.startsWith("shell settings get ")) {
        if (qEnvironmentVariableIsSet("TEST_READ_FAIL") || (data.contains(key) && qEnvironmentVariableIsSet("TEST_VERIFY_FAIL"))) {
            fprintf(stderr, "Permission denied\n");
            return 1;
        }
        if (qEnvironmentVariableIsSet("TEST_EMPTY_READ"))
            return 0;
        printf("%s\n", data.value(key, "null").toString().toUtf8().constData());
        if (cmd.contains("__clock__"))
            printf("__clock__=%d,%lld\n", serial == "alpha" ? 1 : 0, static_cast<long long>(QDateTime::currentSecsSinceEpoch() + 2));
    } else if (cmd.contains("org.qtscrcpy.tools.AppCatalog")) {
        char input[16384] = {};
        if (!fgets(input, sizeof(input), stdin) || !QByteArray::fromBase64(input).startsWith("PK"))
            return 1;
        if (qEnvironmentVariableIsSet("TEST_FALLBACK"))
            return 2;
        if (qEnvironmentVariableIsSet("TEST_CATALOG_FAIL") && serial == "beta")
            return 3;
        if (cmd.contains("'icons'")) {
            const auto names = cmd.section("'icons' ", 1).split(' ', Qt::SkipEmptyParts);
            for (auto p : names) {
                p.remove('\'');
                QImage icon(48, 48, QImage::Format_ARGB32);
                icon.fill(p.contains("helper") ? 0xff2878bc : 0xff388977);
                QBuffer data;
                data.open(QIODevice::WriteOnly);
                icon.save(&data, "PNG");
                printf("QSCAPP\t{\"package\":\"%s\",\"icon\":\"%s\"}\n", p.toUtf8().constData(), data.data().toBase64().constData());
            }
            printf("QSCEND\t%d\n", int(names.size()));
            return 0;
        }
        if (cmd.contains("'inspect'")) {
            const auto pkg = cmd.section('\'', -2, -2);
            printf(
                "QSCAPP\t{\"package\":\"%s\",\"label\":\"设备助手\",\"code\":\"110\",\"versionName\":\"1.10.0\","
                "\"data\":\"/data/user/0/com.example.helper\",\"launcher\":\"com.example.helper/.MainActivity\",\"abis\":[\"arm64-v8a\",\"x86_64\"],"
                "\"certificates\":[\"1234567890123456789012345678901234567890123456789012345678901234\"],\"path\":\"/data/app/com.example.helper/base.apk\","
                "\"permissions\":[{\"name\":\"android.permission.CAMERA\",\"granted\":false},{\"name\":\"android.permission.INTERNET\",\"granted\":true}]}"
                "\nQSCEND\t1\n",
                pkg.toUtf8().constData());
            return 0;
        }
        if (qEnvironmentVariableIsSet("TEST_MATRIX")) {
            if (serial == "alpha")
                printf("QSCAPP\t{\"package\":\"com.example.office\",\"code\":\"500\",\"versionName\":\"5.0.0\",\"label\":\"办公助手\"}\n");
            else
                printf("QSCAPP\t{\"package\":\"com.example.notes\",\"code\":\"300\",\"versionName\":\"3.0.0\",\"label\":\"记事本\"}\n");
        }
        if (qEnvironmentVariableIsSet("TEST_SLOW"))
            QThread::msleep(1000);
        printf(
            "QSCAPP\t{\"label\":\"设备助手\",\"package\":\"com.example.helper\",\"versionName\":\"%s\",\"code\":\"%s\","
            "\"installed\":1706000000000,\"updated\":1720000000000,\"path\":\"/data/app/com.example.helper/base.apk\","
            "\"enabled\":true,\"system\":false,\"min\":23,\"target\":34,\"uid\":10126,\"bytes\":13423622,\"splits\":0,\"installer\":\"com.android.vending\"}\n",
            serial == "alpha" ? "1.10.0" : "1.9.0",
            serial == "alpha" ? "110" : "99");
        printf(
            "QSCAPP\t{\"label\":\"系统设置\",\"package\":\"com.android.settings\",\"versionName\":\"14\",\"code\":\"34\",\"enabled\":true,\"system\":true,"
            "\"path\":\"/data/app/long-directory-name-for-the-application-package-test/com.android.settings-01234567890123456789/base.apk\"}\n"
            "QSCAPP\t{\"label\":\"录音机\",\"package\":\"com.example.helper.audio\",\"versionName\":\"2.3\",\"code\":\"23\",\"system\":false,\"enabled\":"
            "false}\n"
            "QSCAPP\t{\"label\":\"计算器\",\"package\":\"com.android.calculator\",\"versionName\":\"8.4\",\"code\":\"9007199254740993\",\"system\":true,"
            "\"enabled\":true}\n"
            "QSCEND\t%d\n",
            qEnvironmentVariableIsSet("TEST_MATRIX") ? 5 : 4);
    } else if (cmd.contains("dumpsys package packages")) {
        if (qEnvironmentVariableIsSet("TEST_CATALOG_FAIL") && serial == "beta")
            return 3;
        printf("package:/data/app/base.apk=com.example.fallback\n  Package [com.example.fallback] (1234):\n"
               "    versionCode=28 minSdk=23 targetSdk=28\n    versionName=9\n    flags=[ SYSTEM ]\nQSCEND\n");
    } else if (cmd.startsWith("shell pm list packages --show-versioncode")) {
        const auto code = data.value(serial + "/installed", qEnvironmentVariable("TEST_VERSION", serial == "alpha" ? "2" : "1")).toString();
        if (code == "invalid" || (data.contains(serial + "/installed") && qEnvironmentVariableIsSet("TEST_NO_VERIFY")))
            return 0;
        printf("package:com.rom1v.sndcpy.other versionCode:31\n");
        if (code != "missing")
            printf("package:com.rom1v.sndcpy versionCode:%s\n", code.toLatin1().constData());
        printf("QSCEND\n");
    } else if (cmd.startsWith("shell pm path --user 0 ")) {
        printf("package:/data/app/demo/base.apk\npackage:/data/app/demo/split_config.x86.apk\n");
    } else if (cmd.startsWith("pull ")) {
        if (cmd.contains("split_") && qEnvironmentVariableIsSet("TEST_FAILURE"))
            return 2;
        return QFile::copy(qEnvironmentVariable("TEST_APK"), args.at(2)) ? 0 : 2;
    } else if (cmd.contains("getprop")) {
        if (qEnvironmentVariableIsSet("TEST_SAME_DEVICE") && serial != "beta")
            printf("boot=8a023012-a240-4157-9a54-64bcfd402112\n");
        if (qEnvironmentVariableIsSet("TEST_PARTIAL") && serial == "beta") {
            printf("model=Redmi Note\nandroid=12\nlevel: 0\n");
            return 0;
        }
        printf(
            "model=%s\nandroid=14\nip=\n  status: 2\n  level: %d\n  scale: 100\n  temperature: 301\n",
            serial == "alpha" ? "Pixel 8" : "Xiaomi 14",
            serial == "alpha" ? 83 : 100);
        if (serial == "beta" && cmd.contains("ro.build.version.sdk"))
            QThread::msleep(120);
        if (cmd.contains("ro.build.version.sdk")) {
            printf("brand=Google\nmanufacturer=Google\nproduct=shiba\nhardware=tensor\nabi=arm64-v8a\nsdk=34\n"
                   "build=AP2A.240905.003\npatch=2024-09-05\ntimezone=Asia/Shanghai\nlocale=zh-CN\nntp=ntp.aliyun.com\nautoTime=1\n"
                   "Physical size: 1080x2400\nPhysical density: 420\nMemTotal:       8388608 kB\nMemAvailable:   3145728 kB\n"
                   "/dev/block/dm-12  134217728 33554432 100663296 25%% /data\n"
                   "12: wlan0 inet 192.0.2.12/24 scope global wlan0\n");
        }
    } else if (cmd.contains("ResumedActivity")) {
        printf("mResumedActivity: com.example.demo/.Activity\n");
    } else if (cmd.startsWith("pair ")) {
        char line[64] = {};
        if (args.size() != 2 || !fgets(line, sizeof(line), stdin) || QByteArray(line).trimmed() != "012345")
            return 2;
        printf("Successfully paired to test\n");
    } else {
        QFile log(qEnvironmentVariable("TEST_COMMAND_LOG"));
        if (!log.open(QIODevice::Append))
            return 3;
        log.write((serial + " " + cmd + "\n").toUtf8());
        log.close();
        if (qEnvironmentVariableIsSet("TEST_SLOW"))
            QThread::msleep(4000);
        if (cmd.startsWith("push ") && qEnvironmentVariableIsSet("TEST_SLOW_FILES"))
            QThread::msleep(2000);
        if (cmd.contains("/denied/") || (cmd.startsWith("push ") && serial == "beta" && qEnvironmentVariableIsSet("TEST_PUSH_FAIL"))) {
            fprintf(stderr, "Permission denied\n");
            return 1;
        }
        if (qEnvironmentVariableIsSet("TEST_FAILURE")) {
            fprintf(stderr, "Failure [TEST_FAILURE]\n");
        } else if (cmd.startsWith("shell pm enable ") || cmd.startsWith("shell pm disable-user ")) {
            printf("Package %s new state: %s\n", args.last().toLatin1().constData(), args.contains("enable") ? "enabled" : "disabled-user");
        } else if (cmd.startsWith("shell am start ")) {
            printf("Starting: Intent\nStatus: ok\n");
        } else if (cmd.startsWith("shell am force-stop ")) {
            return 0;
        } else if (cmd.startsWith("install ")) {
            data.setValue(serial + "/installed", qEnvironmentVariableIsSet("TEST_MISMATCH") ? "3" : "2");
            printf("Success\n");
        } else if (cmd.startsWith("shell settings put ")) {
            QString v = args.value(5);
            if (!v.startsWith('\'') || !v.endsWith('\''))
                return 4;
            v = v.mid(1, v.size() - 2).replace("'\\''", "'");
            data.setValue(key, qEnvironmentVariableIsSet("TEST_MISMATCH") ? QString("mismatch") : v);
        } else if (cmd.startsWith("shell settings delete ")) {
            data.remove(key);
            printf("Deleted 1 rows\n");
        } else {
            printf("Success\n");
        }
    }
    return 0;
}
