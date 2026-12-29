#include "apkexport.h"
#include "appcatalog.h"
#include "appinspection.h"
#include "batchtask.h"
#include "batchtooldialog.h"
#include "config.h"
#include "lanscandialog.h"
#include "tablecsv.h"
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStyleOptionButton>
#include <QTabBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

class ToolTests : public QObject
{
    Q_OBJECT
    QTemporaryDir dir;
private slots:
    void initTestCase()
    {
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        QCoreApplication::setAttribute(Qt::AA_DisableWindowContextHelpButton);
#endif
        QVERIFY(dir.isValid());
        QString path = QCoreApplication::applicationDirPath() + "/tool_stub";
#ifdef Q_OS_WIN
        path += ".exe";
#endif
        QVERIFY(QFileInfo(path).isExecutable());
        qputenv("QTSCRCPY_ADB_PATH", path.toLocal8Bit());
        qputenv("QTSCRCPY_CONFIG_PATH", dir.path().toLocal8Bit());
        qputenv("QTSCRCPY_DEFAULT_CONFIG_PATH", dir.path().toLocal8Bit());
        qputenv("TEST_COMMAND_LOG", dir.filePath("commands").toUtf8());
    }
    void scheduling()
    {
        using namespace batch;
        Scheduler scheduler;
        QVector<Task> tasks;
        for (int i = 0; i < 6; ++i) {
            Task task;
            task.id = i + 1;
            task.serial = i < 3 ? "alpha" : "beta";
            task.target = "com.example.demo";
            task.action = Action::ClearCache;
            tasks.append(task);
        }
        QSet<QString> active;
        QSet<quint64> finished;
        connect(&scheduler, &Scheduler::dispatched, this, [&](const Task &task) {
            QVERIFY(!active.contains(task.serial));
            active.insert(task.serial);
            QVERIFY(active.size() <= 2);
        });
        connect(&scheduler, &Scheduler::settled, this, [&](quint64 id, State, const QString &, const QString &) {
            QVERIFY(!finished.contains(id));
            finished.insert(id);
            active.remove(tasks.at(int(id) - 1).serial);
        });
        scheduler.start(tasks, 2);
        scheduler.start(tasks, 2);
        QTRY_VERIFY(!scheduler.busy());
        QCOMPARE(scheduler.count(State::Success), 6);
        finished.clear();
        qputenv("TEST_FAILURE", "1");
        scheduler.start(tasks.mid(0, 1), 1);
        QTRY_VERIFY(!scheduler.busy());
        qunsetenv("TEST_FAILURE");
        QCOMPARE(scheduler.count(State::Failed), 1);
        finished.clear();
        qputenv("TEST_SLOW", "1");
        scheduler.start(tasks, 1);
        QTest::qWait(150);
        scheduler.cancel();
        scheduler.cancel();
        QTRY_VERIFY(!scheduler.busy());
        QCOMPARE(scheduler.done(), 6);
        QCOMPARE(scheduler.count(State::Canceled), 5);
        QCOMPARE(scheduler.count(State::Uncertain), 1);
        ToolCommand timeout(this);
        int completions = 0;
        connect(&timeout, &ToolCommand::completed, this, [&](ToolCommand::Outcome outcome) {
            QCOMPARE(outcome, ToolCommand::Timeout);
            ++completions;
        });
        timeout.start("alpha", { "install", "file.apk" }, 100);
        QTRY_COMPARE(completions, 1);
        QTest::qWait(100);
        QCOMPARE(completions, 1);
        qunsetenv("TEST_SLOW");
    }

    void restore()
    {
        auto &c = Config::getInstance();
        c.setBatchUiValue("Parallel", 7);
        c.setBatchUiValue("RemoteDir", "/sdcard/test/");
        c.setBatchUiValue("SetKey", "screen_off_timeout");
        c.setBatchUiValue("SetValue", "43210");
        for (int pass = 0; pass < 2; ++pass) {
            BatchToolDialog dlg;
            dlg.show();
            QListWidget *devices = nullptr;
            QTRY_VERIFY_WITH_TIMEOUT(
                ([&]() {
                    for (auto w : dlg.findChildren<QListWidget *>())
                        if (w->count() == 3)
                            devices = w;
                    return devices != nullptr;
                })(),
                5000);
            QVERIFY(!(devices->item(2)->flags() & Qt::ItemIsEnabled));
            QVERIFY(QMetaObject::invokeMethod(&dlg, "onSelectAllDevices"));
            QCOMPARE(devices->item(0)->checkState(), Qt::Checked);
            QCOMPARE(devices->item(2)->checkState(), Qt::Unchecked);
            dlg.close();
            QCOMPARE(c.getBatchUiValue("RemoteDir").toString(), QString("/sdcard/test/"));
            QCOMPARE(c.getBatchUiValue("SetValue").toString(), QString("43210"));
            QCOMPARE(c.getBatchUiValue("Parallel").toInt(), 7);
        }
    }
    void cleanup()
    {
        for (auto env : { "TEST_FAILURE",
                          "TEST_APK",
                          "TEST_SAME_DEVICE",
                          "TEST_CATALOG_FAIL",
                          "TEST_MATRIX",
                          "TEST_FALLBACK",
                          "TEST_VERSION",
                          "TEST_NO_VERIFY",
                          "TEST_OFFLINE",
                          "TEST_SLOW",
                          "TEST_PARTIAL",
                          "TEST_READ_FAIL",
                          "TEST_VERIFY_FAIL",
                          "TEST_EMPTY_READ",
                          "TEST_MISMATCH",
                          "TEST_REPLACED" })
            qunsetenv(env);
        QFile::remove(dir.filePath("commands"));
        QSettings(dir.filePath("stub.ini"), QSettings::IniFormat).clear();
    }

    void ntpDefault()
    {
        auto &c = Config::getInstance();
        c.setBatchUiValue("SetNs", "system");
        c.setBatchUiValue("SetKey", "screen_off_timeout");
        c.setBatchUiValue("SetValue", "43210");
        c.setBatchUiValue("NtpServer", "");
        BatchToolDialog dlg;
        dlg.show();
        auto key = dlg.findChild<QComboBox *>("settingKey");
        auto ns = dlg.findChild<QComboBox *>("settingNamespace");
        auto value = dlg.findChild<QLineEdit *>("settingValue");
        auto tabs = dlg.findChild<QStackedWidget *>("operations");
        tabs->setCurrentIndex(3);
        QCOMPARE(key->currentData().toString(), QString("ntp_server"));
        QCOMPARE(ns->currentText(), QString("global"));
        QCOMPARE(value->text(), QString("ntp.aliyun.com"));
        value->selectAll();
        QTest::keyClicks(value, "time.example.org");
        dlg.findChild<QPushButton *>("lastSetting")->click();
        QCOMPARE(key->currentData().toString(), QString("screen_off_timeout"));
        QCOMPARE(ns->currentText(), QString("system"));
        QCOMPARE(value->text(), QString("43210"));
        tabs->setCurrentIndex(0);
        tabs->setCurrentIndex(3);
        QCOMPARE(value->text(), QString("43210"));
        dlg.close();
        dlg.show();
        QCOMPARE(key->currentData().toString(), QString("ntp_server"));
        QCOMPARE(ns->currentText(), QString("global"));
        QCOMPARE(value->text(), QString("time.example.org"));
        dlg.close();
        c.setBatchUiValue("NtpServer", "");
    }

    void parseDeviceInfo()
    {
        DeviceInfo d;
        d.serial = "192.0.2.5:5555";
        DeviceInfoProvider::parseDetails(
            d,
            "model=AV1 IB2\r\nandroid=13\nPhysical size: 1440x3200\nOverride size: 1080x2400\n"
            "Physical density: 480\n  level: 7\nscale: 10\ntemperature: -12\nntp=null\nautoTime=0\n"
            "MemTotal:   4194304 kB\n/dev/block/data 8388608 4194304 4194304 50% /data\n");
        QCOMPARE(d.model, QString("AV1 IB2"));
        QCOMPARE(d.ip, QString("192.0.2.5"));
        QCOMPARE(d.resolution, QString("1080x2400"));
        QCOMPARE(d.battery, QString("70"));
        QCOMPARE(d.temperature, QStringLiteral("-1.2 °C"));
        QCOMPARE(d.memory, QString("4.0 GiB"));
        QCOMPARE(d.storage, QString("4.0 GiB / 8.0 GiB"));
        QCOMPARE(d.ntp, DeviceInfoProvider::tr("System default"));
        QVERIFY(d.error.isEmpty());
        DeviceInfo invalid;
        DeviceInfoProvider::parseDetails(invalid, "level: -1\nscale: 0\nend=1");
        QVERIFY(invalid.battery.isEmpty());
        QVERIFY(!invalid.error.isEmpty());
    }

    void settingsLifecycle()
    {
        QSettings data(dir.filePath("stub.ini"), QSettings::IniFormat);
        const QString key = "alpha/global/ntp_server";
        data.setValue(key, "ntp.aliyun.com");
        data.sync();
        BatchToolDialog dlg;
        dlg.show();
        auto devices = dlg.findChild<QListWidget *>("devices");
        QTRY_COMPARE(devices->count(), 3);
        QVERIFY(QMetaObject::invokeMethod(&dlg, "onSelectAllDevices"));
        dlg.findChild<QStackedWidget *>("operations")->setCurrentIndex(3);
        auto read = dlg.findChild<QPushButton *>("readSetting");
        auto apply = dlg.findChild<QPushButton *>("execute");
        auto restore = dlg.findChild<QPushButton *>("restoreSetting");
        auto compare = dlg.findChild<QTableWidget *>("settingComparison");
        auto edit = dlg.findChild<QLineEdit *>("settingValue");
        edit->clear();
        QVERIFY(!apply->isEnabled());
        QVERIFY(read->isEnabled());
        read->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(compare->rowCount(), 2);
        QCOMPARE(compare->item(0, 1)->text(), QString("ntp.aliyun.com"));
        QCOMPARE(compare->item(1, 1)->text(), BatchToolDialog::tr("Not set"));
        QCOMPARE(compare->item(0, 3)->text(), BatchToolDialog::tr("Enabled"));
        QVERIFY(compare->item(0, 4)->text().endsWith(" s"));
        QVERIFY(!restore->isEnabled());
        edit->setText("ntp.aliyun.com");
        respond(&dlg, QDialogButtonBox::Yes);
        apply->click();
        QTRY_VERIFY(!dlg.isBusy());
        QVERIFY(restore->isEnabled());
        QCOMPARE(compare->item(1, 1)->text(), QString("ntp.aliyun.com"));
        QCOMPARE(compare->item(1, 2)->text(), BatchToolDialog::tr("Not set"));
        QFile log(dir.filePath("commands"));
        QVERIFY(log.open(QIODevice::ReadOnly));
        auto output = log.readAll();
        log.close();
        QVERIFY(!output.contains("alpha shell settings put"));
        QCOMPARE(output.count("beta shell settings put"), 1);
        edit->setText("time.example.org");
        respond(&dlg, QDialogButtonBox::Yes);
        apply->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(compare->item(1, 2)->text(), BatchToolDialog::tr("Not set"));
        data.sync();
        QCOMPARE(data.value(key).toString(), QString("time.example.org"));
        data.setValue(key, "external.example");
        data.sync();
        respond(&dlg, QDialogButtonBox::Yes);
        restore->click();
        QTRY_VERIFY(!dlg.isBusy());
        data.sync();
        QVERIFY(!data.contains("beta/global/ntp_server"));
        QCOMPARE(data.value(key).toString(), QString("external.example"));
        QCOMPARE(compare->item(0, 1)->text(), QString("external.example"));
        QVERIFY(restore->isEnabled());
        data.setValue(key, "time.example.org");
        data.sync();
        respond(&dlg, QDialogButtonBox::Yes);
        restore->click();
        QTRY_VERIFY(!dlg.isBusy());
        data.sync();
        QCOMPARE(data.value(key).toString(), QString("ntp.aliyun.com"));
        QVERIFY(!restore->isEnabled());
        devices->item(1)->setCheckState(Qt::Unchecked);
        respond(&dlg, QDialogButtonBox::Yes);
        apply->click();
        QTRY_VERIFY(!dlg.isBusy());
        QVERIFY(restore->isEnabled());
        qputenv("TEST_REPLACED", "1");
        restore->click();
        QTRY_VERIFY(!dlg.isBusy());
        QVERIFY(!restore->isEnabled());
        data.sync();
        QCOMPARE(data.value(key).toString(), QString("time.example.org"));
        dlg.close();
    }

    void settingErrors()
    {
        using namespace batch;
        Task task;
        task.serial = "alpha";
        task.target = "global/custom";
        task.settingValue = "a'b test";
        task.action = Action::Settings;
        Scheduler scheduler;
        for (const auto flag : { "TEST_READ_FAIL", "TEST_EMPTY_READ", "TEST_MISMATCH", "TEST_VERIFY_FAIL" }) {
            QSettings(dir.filePath("stub.ini"), QSettings::IniFormat).clear();
            qputenv(flag, "1");
            scheduler.start({ task }, 1);
            QTRY_VERIFY(!scheduler.busy());
            QCOMPARE(scheduler.done(), 1);
            const auto expected = QByteArray(flag) == "TEST_VERIFY_FAIL" ? State::Uncertain : State::Failed;
            QCOMPARE(scheduler.count(expected), 1);
            if (QByteArray(flag) == "TEST_READ_FAIL" || QByteArray(flag) == "TEST_EMPTY_READ")
                QVERIFY(!QFile::exists(dir.filePath("commands")));
            qunsetenv(flag);
        }
        task.target = "global/auto_time";
        task.settingValue = "2";
        QVERIFY(!task.validationError().isEmpty());
        task.action = Action::ReadSetting;
        task.settingValue.clear();
        QVERIFY(task.validationError().isEmpty());
        task.target = "global/invalid;test";
        QVERIFY(!task.validationError().isEmpty());
    }

    void managerAndGroups()
    {
        auto &c = Config::getInstance();
        c.setBatchUiValue("DeviceBookV1", QVariantMap());
        QSettings data(dir.filePath("stub.ini"), QSettings::IniFormat);
        data.setValue("wireless", true);
        data.sync();
        BatchToolDialog dlg;
        dlg.show();
        auto devices = dlg.findChild<QListWidget *>("devices");
        auto groups = dlg.findChild<QComboBox *>("deviceGroup");
        QTRY_COMPARE(devices->count(), 4);
        const QString wifi = "192.0.2.19:5555";
        DeviceBook cache;
        QVERIFY(!cache.serials().contains("other"));
        QVERIFY(!cache.canReconnect(wifi));
        data.setValue("wireless", false);
        data.sync();
        dlg.requestRefresh();
        QTRY_COMPARE(devices->count(), 3);
        QSignalSpy reconnected(&dlg, &BatchToolDialog::deviceReconnected);
        QTimer::singleShot(0, &dlg, [&]() {
            auto panel = dlg.findChild<QDialog *>("deviceManager");
            QVERIFY(panel);
            QTimer::singleShot(15000, panel, &QDialog::reject);
            auto list = panel->findChild<QTableWidget *>("savedDevices");
            auto search = panel->findChild<QLineEdit *>("managedSearch");
            auto star = panel->findChild<QPushButton *>("favorite");
            auto reconnect = panel->findChild<QPushButton *>("reconnect");
            QCOMPARE(list->rowCount(), 3);
            search->setText("alpha");
            list->selectRow(0);
            QTimer::singleShot(0, panel, []() {
                auto input = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                if (input) {
                    input->setTextValue(QStringLiteral("测试机一"));
                    input->accept();
                }
            });
            panel->findChild<QPushButton *>("editAlias")->click();
            QCOMPARE(c.getNickName("alpha"), QStringLiteral("测试机一"));
            QTimer::singleShot(0, panel, []() {
                auto input = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                if (input) {
                    input->setTextValue(QStringLiteral("实验室"));
                    input->accept();
                }
            });
            panel->findChild<QPushButton *>("setGroup")->click();
            QCOMPARE(DeviceBook().entry("alpha").group, QStringLiteral("实验室"));
            star->click();
            QVERIFY(DeviceBook().entry("alpha").favorite);
            QVERIFY(!reconnect->isEnabled());
            search->setText(wifi);
            list->selectRow(0);
            QVERIFY(!reconnect->isEnabled());
            star->click();
            QVERIFY(reconnect->isEnabled());
            respond(panel, QDialogButtonBox::Cancel);
            reconnect->click();
            QVERIFY(reconnect->isEnabled());
            QCOMPARE(reconnected.count(), 0);
            respond(panel, QDialogButtonBox::Ok);
            reconnect->click();
            QTRY_COMPARE(reconnected.count(), 1);
            QVERIFY(!reconnect->isEnabled());
            panel->reject();
        });
        dlg.findChild<QPushButton *>("manageDevices")->click();
        QVERIFY(QMetaObject::invokeMethod(&dlg, "onSelectAllDevices"));
        groups->setCurrentIndex(groups->findData(QStringLiteral("group/实验室")));
        QVERIFY(!devices->item(0)->isHidden());
        QVERIFY(devices->item(1)->isHidden());
        QCOMPARE(devices->item(1)->checkState(), Qt::Unchecked);
        QVERIFY(devices->item(0)->text().contains(QStringLiteral("测试机一")));
        c.setNickName("alpha", "Phone");
        dlg.close();
        c.setBatchUiValue("DeviceBookV1", QVariantMap());
    }
    void retryAndFilter()
    {
        BatchToolDialog dlg;
        dlg.show();
        auto devices = dlg.findChild<QListWidget *>("devices");
        QTRY_COMPARE(devices->count(), 3);
        auto tabs = dlg.findChild<QStackedWidget *>("operations");
        tabs->setCurrentIndex(0);
        QVERIFY(QMetaObject::invokeMethod(&dlg, "onSelectAllDevices"));
        auto directory = dlg.findChild<QLineEdit *>("targetDirectory");
        directory->setText("/denied/");
        auto table = dlg.findChild<QTableView *>("results");
        auto execute = dlg.findChild<QPushButton *>("execute");
        auto retry = dlg.findChild<QPushButton *>("retry");
        auto file = dir.filePath("sample file.txt");
        QFile tmp(file);
        QVERIFY(tmp.open(QIODevice::WriteOnly));
        tmp.close();
        QMimeData data;
        data.setUrls({ QUrl::fromLocalFile(file), QUrl::fromLocalFile(file) });
        QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&dlg, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&dlg, &drop);
        QCOMPARE(dlg.findChild<QListWidget *>("files")->count(), 1);
        execute->click();
        QVERIFY(dlg.isBusy());
        QTRY_VERIFY(!dlg.isBusy());
        auto model = table->model();
        QCOMPARE(model->rowCount(), 2);
        QVERIFY(retry->isEnabled());
        table->sortByColumn(0, Qt::DescendingOrder);
        dlg.findChild<QComboBox *>("taskDevice")->setCurrentIndex(1);
        QCOMPARE(model->rowCount(), 1);
        const auto id = model->index(0, 0).data(Qt::UserRole);
        directory->setText("/sdcard/工作 'A'/");
        respond(&dlg, QDialogButtonBox::Yes);
        retry->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(model->rowCount(), 1);
        QCOMPARE(model->index(0, 0).data(Qt::UserRole), id);
        QCOMPARE(model->index(0, 5).data().toInt(), 2);
        QCOMPARE(model->index(0, 3).data().toString(), batch::stateName(batch::State::Success));
        QVERIFY(!retry->isEnabled());
        dlg.findChild<QComboBox *>("taskDevice")->setCurrentIndex(2);
        qputenv("TEST_OFFLINE", "1");
        retry->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(model->index(0, 5).data().toInt(), 1);
        QCOMPARE(model->index(0, 3).data().toString(), batch::stateName(batch::State::Failed));
        QVERIFY(retry->isEnabled());
        QFile log(dir.filePath("commands"));
        QVERIFY(log.open(QIODevice::ReadOnly));
        auto out = log.readAll();
        QCOMPARE(out.count(" push "), 1);
        QVERIFY(out.contains("alpha push "));
        QVERIFY(out.contains("'\\''A"));
        dlg.close();
    }

    void confirmRetry()
    {
        BatchToolDialog dlg;
        dlg.show();
        auto devices = dlg.findChild<QListWidget *>("devices");
        QTRY_COMPARE(devices->count(), 3);
        devices->item(0)->setCheckState(Qt::Checked);
        auto tabs = dlg.findChild<QStackedWidget *>("operations");
        tabs->setCurrentIndex(2);
        dlg.findChild<QComboBox *>("appAction")->setCurrentIndex(3);
        dlg.findChild<QComboBox *>("packages")->setEditText("com.example.original");
        auto execute = dlg.findChild<QPushButton *>("execute");
        auto retry = dlg.findChild<QPushButton *>("retry");
        qputenv("TEST_FAILURE", "1");
        respond(&dlg, QDialogButtonBox::Yes);
        execute->click();
        QTRY_VERIFY(!dlg.isBusy());
        QVERIFY(retry->isEnabled());
        dlg.findChild<QComboBox *>("packages")->setEditText("com.example.changed");
        respond(&dlg, QDialogButtonBox::No);
        retry->click();
        QTRY_VERIFY(!dlg.isBusy());
        auto model = dlg.findChild<QTableView *>("results")->model();
        QCOMPARE(model->index(0, 5).data().toInt(), 1);
        qunsetenv("TEST_FAILURE");
        respond(&dlg, QDialogButtonBox::Yes);
        retry->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(model->index(0, 5).data().toInt(), 2);
        tabs->setCurrentIndex(3);
        auto key = dlg.findChild<QComboBox *>("settingKey");
        key->setEditText("original_key");
        dlg.findChild<QLineEdit *>("settingValue")->setText("original_value");
        qputenv("TEST_FAILURE", "1");
        respond(&dlg, QDialogButtonBox::Yes);
        execute->click();
        QTRY_VERIFY(!dlg.isBusy());
        QVERIFY(retry->isEnabled());
        key->setEditText("changed_key");
        dlg.findChild<QLineEdit *>("settingValue")->setText("changed_value");
        qunsetenv("TEST_FAILURE");
        respond(&dlg, QDialogButtonBox::Yes);
        retry->click();
        QTRY_VERIFY(!dlg.isBusy());
        QFile log(dir.filePath("commands"));
        QVERIFY(log.open(QIODevice::ReadOnly));
        auto out = log.readAll();
        QCOMPARE(out.count("com.example.original"), 2);
        QCOMPARE(out.count("original_key"), 2);
        QCOMPARE(out.count("original_value"), 2);
        QVERIFY(!out.contains("changed"));
        dlg.close();
    }

    void stopAndPair()
    {
        LanScanDialog dlg;
        dlg.show();
        auto table = dlg.findChild<QTableWidget *>("endpoints");
        auto first = new LanSession(&dlg);
        QVERIFY(QMetaObject::invokeMethod(&dlg, "attachSession", Q_ARG(LanSession *, first)));
        const QString addr = "192.0.2.1:5555";
        first->candidate(addr, "", "TCP", false);
        first->candidate(addr, "test", "mDNS", false);
        QCOMPARE(table->rowCount(), 1);
        QVERIFY(QMetaObject::invokeMethod(&dlg, "stop"));
        first->candidate("192.0.2.2:5555", "", "ADB", false);
        QCOMPARE(table->rowCount(), 1);
        auto second = new LanSession(&dlg);
        QVERIFY(QMetaObject::invokeMethod(&dlg, "attachSession", Q_ARG(LanSession *, second)));
        QCOMPARE(table->rowCount(), 0);
        first->candidate(addr, "old", "ADB", false);
        QCOMPARE(table->rowCount(), 0);
        second->candidate(addr, "test", "mDNS", true);
        second->candidate(addr, "test", "ADB", false);
        second->finished();
        QCOMPARE(table->rowCount(), 2);
        QVERIFY(!(table->item(0, 0)->flags() & Qt::ItemIsUserCheckable));
        QVERIFY(!(table->item(1, 0)->flags() & Qt::ItemIsUserCheckable));
        QTimer::singleShot(0, &dlg, [&dlg]() {
            auto edit = dlg.findChild<QLineEdit *>("pairCode");
            auto box = dlg.findChild<QDialogButtonBox *>();
            QVERIFY(edit && box);
            edit->setText("123");
            QVERIFY(!box->button(QDialogButtonBox::Ok)->isEnabled());
            edit->setText("012345");
            box->button(QDialogButtonBox::Ok)->click();
        });
        qobject_cast<QPushButton *>(table->cellWidget(0, 6))->click();
        QTRY_COMPARE(table->item(0, 5)->text(), LanScanDialog::tr("Paired"));
        QTRY_VERIFY(qobject_cast<QPushButton *>(table->cellWidget(1, 6))->isEnabled());
        dlg.close();
    }

    void manyTasks_data()
    {
        QTest::addColumn<int>("count");
        QTest::newRow("1000") << 1000;
        QTest::newRow("5000") << 5000;
    }
    void manyTasks()
    {
        QFETCH(int, count);
        using namespace batch;
        ResultModel model(nullptr);
        ResultFilter filter(&model);
        QVector<Task> tasks;
        for (int i = 0; i < count; ++i) {
            Task t;
            t.id = i + 1;
            t.serial = QString::number(i % 50);
            tasks.append(t);
        }
        QElapsedTimer timer;
        timer.start();
        model.resetTasks(tasks);
        QCOMPARE(filter.rowCount(), count);
        for (const auto &t : tasks) {
            model.dispatch(t);
            model.settle(t.id, State::Failed, "test", {});
        }
        filter.sort(0);
        filter.filter(int(State::Failed), "5");
        QCOMPARE(filter.rowCount(), count / 50);
        qInfo() << "Model update and filtering (ms)" << timer.elapsed();
    }

    void cancelDuringPreparation()
    {
        using namespace batch;
        QFile tmp(dir.filePath("test.txt"));
        QVERIFY(tmp.open(QIODevice::WriteOnly));
        tmp.close();
        Task task;
        task.serial = "alpha";
        task.target = tmp.fileName();
        task.directory = "/sdcard/";
        task.id = 42;
        Scheduler scheduler;
        qputenv("TEST_SLOW", "1");
        scheduler.start({ task }, 1);
        QTRY_VERIFY(QFileInfo(dir.filePath("commands")).size() > 0);
        scheduler.cancel();
        QTRY_VERIFY(!scheduler.busy());
        QCOMPARE(scheduler.count(State::Canceled), 1);
        QFile log(dir.filePath("commands"));
        QVERIFY(log.open(QIODevice::ReadOnly));
        const auto data = log.readAll();
        QVERIFY(data.contains("mkdir"));
        QVERIFY(!data.contains(" push "));
    }
    void closeDuringTask()
    {
        qputenv("TEST_SLOW", "1");
        BatchToolDialog dlg;
        dlg.show();
        auto devices = dlg.findChild<QListWidget *>("devices");
        QTRY_COMPARE(devices->count(), 3);
        devices->item(0)->setCheckState(Qt::Checked);
        dlg.findChild<QStackedWidget *>("operations")->setCurrentIndex(2);
        dlg.findChild<QComboBox *>("appAction")->setCurrentIndex(1);
        dlg.findChild<QComboBox *>("packages")->setEditText("com.example.demo");
        respond(&dlg, QDialogButtonBox::Yes);
        dlg.findChild<QPushButton *>("execute")->click();
        QTRY_VERIFY(QFileInfo(dir.filePath("commands")).size() > 0);
        respond(&dlg, QDialogButtonBox::No);
        QTest::keyClick(&dlg, Qt::Key_Escape);
        QVERIFY(dlg.isBusy() && dlg.isVisible());
        respond(&dlg, QDialogButtonBox::Yes);
        QTest::keyClick(&dlg, Qt::Key_Escape);
        QTRY_VERIFY(!dlg.isBusy() && !dlg.isVisible());
        for (int i = 0; i < 20; ++i) {
            dlg.show();
            QTest::qWait(10);
            dlg.close();
        }
        QTRY_VERIFY(dlg.findChildren<ToolCommand *>().isEmpty());
    }
    void validateTargets()
    {
        batch::Task task;
        task.action = batch::Action::ClearData;
        task.target = "example;echo";
        QVERIFY(!task.validationError().isEmpty());
        task.action = batch::Action::Settings;
        task.target = "system/screen_brightness";
        task.settingValue = "256";
        QVERIFY(!task.validationError().isEmpty());
        task.settingValue = "100";
        QVERIFY(task.validationError().isEmpty());
        task.settingValue = "100\n";
        QVERIFY(!task.validationError().isEmpty());
        task.target = "secure/";
        task.settingValue = "1";
        QVERIFY(!task.validationError().isEmpty());
    }
    void csv()
    {
        batch::ResultModel results(nullptr);
        batch::Task task;
        task.id = 2;
        task.serial = "=sample";
        task.target = dir.filePath("中文,试验.apk");
        results.resetTasks({ task });
        results.dispatch(task);
        results.settle(task.id, batch::State::Failed, "error", "detail \"quoted\"");
        const QString path = dir.filePath("result.csv");
        const QString headers = "Device,File/Target,Action,Status,Detail,Tries";
        QVERIFY(saveTableCsv(path, headers, &results, batch::ResultModel::ExportRole).isEmpty());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto content = file.readAll();
        QVERIFY(content.startsWith(QByteArray::fromHex("efbbbf") + headers.toUtf8()));
        QVERIFY(content.contains("'=sample"));
        QVERIFY(content.contains("中文,试验.apk"));
        QVERIFY(content.contains("detail \"\"quoted\"\""));
        QVERIFY(content.endsWith(",\"1\"\n"));
        QVERIFY(!saveTableCsv(dir.path(), headers, &results).isEmpty());
    }

    void catalog()
    {
        using namespace batch;
        QVERIFY(AppCatalog::parse("QSCAPP\t{\"package\":\"demo\",\"code\":\"3\"}\n").isEmpty());
        QVERIFY(AppCatalog::parse("QSCAPP\t{}\nQSCEND\t1\n").isEmpty());
        QVERIFY(AppCatalog::parse("QSCAPP\t{\"package\":\"demo\",\"code\":\"3\"}\nQSCEND\t2\n").isEmpty());
        AppCatalog reader;
        int received = 0;
        QVector<QJsonObject> rows;
        QString warning;
        connect(&reader, &AppCatalog::loaded, this, [&](const QVector<QJsonObject> &apps, const QString &msg) {
            ++received;
            rows = apps;
            warning = msg;
        });
        qputenv("TEST_SLOW", "1");
        reader.read("alpha", "1");
        reader.cancel();
        qunsetenv("TEST_SLOW");
        reader.read("beta", "2");
        QTRY_COMPARE(received, 1);
        QVERIFY2(warning.isEmpty(), qPrintable(warning));
        QCOMPARE(rows.size(), 4);
        QCOMPARE(rows.first().value("label").toString(), QStringLiteral("设备助手"));
        QCOMPARE(rows.first().value("code").toString(), QString("99"));
        QCOMPARE(rows.last().value("code").toString(), QString("9007199254740993"));
        qputenv("TEST_FALLBACK", "1");
        reader.read("alpha", "1");
        QTRY_COMPARE(received, 2);
        QVERIFY(!warning.isEmpty());
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().value("versionName").toString(), QString("9"));
        QCOMPARE(rows.first().value("code").toString(), QString("28"));
        QVERIFY(rows.first().value("system").toBool());
    }

    void smartInstall_data()
    {
        QTest::addColumn<QString>("code");
        QTest::addColumn<bool>("compare");
        QTest::addColumn<bool>("downgrade");
        QTest::addColumn<bool>("written");
        QTest::addColumn<int>("result");
        using batch::State;
        QTest::newRow("compare") << "1" << true << false << false << int(State::Success);
        QTest::newRow("same") << "2" << false << false << false << int(State::Skipped);
        QTest::newRow("newer") << "4294967297" << false << false << false << int(State::Failed);
        QTest::newRow("downgrade") << "3" << false << true << true << int(State::Success);
        QTest::newRow("missing") << "missing" << false << false << true << int(State::Success);
        QTest::newRow("unknown") << "invalid" << false << false << false << int(State::Failed);
        QTest::newRow("update") << "1" << false << false << true << int(State::Success);
        QTest::newRow("mismatch") << "1" << false << false << true << int(State::Failed);
        QTest::newRow("readback error") << "1" << false << false << true << int(State::Uncertain);
    }

    void smartInstall()
    {
        using namespace batch;
        QFETCH(QString, code);
        QFETCH(bool, compare);
        QFETCH(bool, downgrade);
        QFETCH(bool, written);
        QFETCH(int, result);
        qputenv("TEST_VERSION", code.toLatin1());
        if (QByteArray(QTest::currentDataTag()) == "mismatch")
            qputenv("TEST_MISMATCH", "1");
        if (QByteArray(QTest::currentDataTag()) == "readback error")
            qputenv("TEST_NO_VERIFY", "1");
        Task task;
        task.serial = "alpha";
        task.target = QFINDTESTDATA("../../QtScrcpy/sndcpy/sndcpy.apk");
        task.action = compare ? Action::CheckApk : Action::Install;
        task.apk = ApkInfo::read(task.target);
        if (!ApkInfo::supported())
            QSKIP("Qt private ZIP reader is unavailable");
        QCOMPARE(task.apk.package, QString("com.rom1v.sndcpy"));
        QCOMPARE(task.apk.code, quint64(2));
        QCOMPARE(task.apk.versionName, QString("1.1"));
        task.smartInstall = !compare;
        if (downgrade)
            task.flags << "-d";
        QCOMPARE(task.needsConfirmation(), downgrade);
        Scheduler scheduler;
        scheduler.start({ task }, 1);
        QTRY_VERIFY(!scheduler.busy());
        QCOMPARE(scheduler.count(State(result)), 1);
        QFile log(dir.filePath("commands"));
        QByteArray commands;
        if (log.open(QIODevice::ReadOnly))
            commands = log.readAll();
        QCOMPARE(commands.count("alpha install "), int(written));
        task.apk.size += 1;
        QVERIFY(!task.validationError().isEmpty());
        QVERIFY(!ApkInfo::manifest(QByteArray::fromHex("030008001000000001000800ffffffff")).valid());
    }

    void appActions()
    {
        using namespace batch;
        Task task;
        task.serial = "alpha";
        task.target = "com.example.helper";
        Scheduler scheduler;
        for (auto action : { Action::Launch, Action::ForceStop, Action::Enable, Action::Disable }) {
            task.action = action;
            QVERIFY(task.needsConfirmation());
            scheduler.start({ task }, 1);
            QTRY_VERIFY(!scheduler.busy());
            QCOMPARE(scheduler.count(State::Success), 1);
            qputenv("TEST_FAILURE", "1");
            scheduler.start({ task }, 1);
            QTRY_VERIFY(!scheduler.busy());
            QCOMPARE(scheduler.count(State::Failed), 1);
            qunsetenv("TEST_FAILURE");
        }
    }

    void duplicateDevices()
    {
        Config::getInstance().setBatchUiValue("DeviceBookV1", QVariantMap());
        QSettings data(dir.filePath("stub.ini"), QSettings::IniFormat);
        data.setValue("wireless", true);
        data.sync();
        qputenv("TEST_SAME_DEVICE", "1");
        const QString wifi = "192.0.2.19:5555";
        DeviceInfoProvider provider(this);
        provider.refresh();
        QTRY_VERIFY(!provider.refreshing());
        provider.collect();
        QTRY_COMPARE(provider.pending(), 0);
        QCOMPARE(provider.usbPeer(wifi), QString("alpha"));
        QCOMPARE(provider.preferred({ wifi, "beta", "alpha" }), QStringList({ "beta", "alpha" }));
        QCOMPARE(provider.preferred({ wifi }), QStringList({ wifi }));
        QCOMPARE(DeviceInfo::connection("adb-ABC._adb-tls-connect._tcp"), QString("Wi-Fi"));
        QCOMPARE(DeviceInfo::connection("emulator-5554"), QString("EMU"));
        DeviceInfo other = provider.info(wifi);
        other.bootId.clear();
        QVERIFY(!other.sameDevice(provider.info("alpha")));
        BatchToolDialog dlg;
        dlg.show();
        auto devices = dlg.findChild<QListWidget *>("devices");
        auto links = dlg.findChild<QComboBox *>("deviceConnection");
        QTRY_COMPARE(devices->count(), 4);
        QTRY_VERIFY(devices->item(3)->text().contains("USB"));
        QVERIFY(QMetaObject::invokeMethod(&dlg, "onSelectAllDevices"));
        QCOMPARE(devices->item(0)->checkState(), Qt::Checked);
        QCOMPARE(devices->item(3)->checkState(), Qt::Unchecked);
        links->setCurrentIndex(links->findData("Wi-Fi"));
        QVERIFY(devices->item(0)->isHidden());
        QCOMPARE(devices->item(0)->checkState(), Qt::Unchecked);
        QVERIFY(QMetaObject::invokeMethod(&dlg, "onSelectAllDevices"));
        QCOMPARE(devices->item(3)->checkState(), Qt::Checked);
        links->setCurrentIndex(links->findData("USB"));
        QVERIFY(devices->item(3)->isHidden());
        QCOMPARE(devices->item(3)->checkState(), Qt::Unchecked);
    }

    void savedDeviceHistory()
    {
        Config::getInstance().setBatchUiValue("DeviceBookV1", QVariantMap());
        DeviceInfoProvider provider(this);
        provider.refresh();
        QTRY_VERIFY(!provider.refreshing());
        DeviceBook book;
        book.observe(provider);
        book.setTags({ "alpha", "beta" }, QStringLiteral("开发, 测试，开发"));
        book.recordResults({ { "alpha", "Launch app 1" } });
        for (int i = 0; i < 12; ++i)
            book.snapshot("alpha", { { "Android", QString::number(i) } });
        const auto saved = DeviceBook().entry("alpha");
        QCOMPARE(saved.tags.size(), 2);
        QCOMPARE(saved.lastResult, QString("Launch app 1"));
        QVERIFY(saved.operated.isValid());
        QCOMPARE(saved.snapshots.size(), 10);
        QCOMPARE(saved.snapshots.first().toMap()["fields"].toMap()["Android"].toString(), QString("11"));
        book.forget("alpha");
        QVERIFY(DeviceBook().entry("alpha").snapshots.isEmpty());
        Config::getInstance().setBatchUiValue("DeviceBookV1", QVariantMap());
    }

    void apkExport()
    {
        using namespace batch;
        QVERIFY(ApkExport::paths("package:/data/app/demo/../a.apk").isEmpty());
        QVERIFY(ApkExport::paths("package:/sdcard/private.txt").isEmpty());
        QVERIFY(ApkExport::paths("package:/data/app/a.apk\nbad").isEmpty());
        qputenv("TEST_APK", QFINDTESTDATA("../../QtScrcpy/sndcpy/sndcpy.apk").toUtf8());
        QTemporaryDir output;
        QVERIFY(output.isValid());
        ApkExport job;
        QSignalSpy done(&job, &ApkExport::finished);
        job.start("alpha", "1", "com.rom1v.sndcpy", output.path());
        QTRY_COMPARE(done.size(), 1);
        const auto folder = done.first()[0].toString();
        QVERIFY2(!folder.isEmpty(), qPrintable(done.first()[1].toString()));
        QVERIFY(QFileInfo::exists(folder + "/base.apk"));
        QVERIFY(QFileInfo::exists(folder + "/split-001.apk"));
        qputenv("TEST_FAILURE", "1");
        job.start("alpha", "1", "com.rom1v.sndcpy", output.path());
        QTRY_COMPARE(done.size(), 2);
        QVERIFY(!done.last()[1].toString().isEmpty());
        job.start("alpha", "1", "com.rom1v.sndcpy", output.path());
        job.cancel();
        QTRY_COMPARE(done.size(), 3);
        QVERIFY(done.last()[0].toString().isEmpty());
        qunsetenv("TEST_FAILURE");
        QFile partial(dir.filePath("incomplete.apk"));
        QVERIFY(partial.open(QIODevice::WriteOnly));
        partial.write(QByteArray("PK\x03\x04", 4) + QByteArray(300, 'a'));
        partial.close();
        qputenv("TEST_APK", partial.fileName().toUtf8());
        job.start("alpha", "1", "com.rom1v.sndcpy", output.path());
        QTRY_COMPARE(done.size(), 4);
        QVERIFY(done.last()[0].toString().isEmpty());
        QCOMPARE(QDir(output.path()).entryList(QDir::NoDotAndDotDot | QDir::Dirs | QDir::Hidden).size(), 1);
    }

    void refreshSamples()
    {
        DeviceInfoProvider provider(this);
        QSignalSpy changes(&provider, &DeviceInfoProvider::infoUpdated);
        provider.refresh();
        QTRY_VERIFY(!provider.refreshing());
        provider.collect();
        QTRY_COMPARE(changes.size(), 2);
        changes.clear();
        provider.refresh(DeviceInfoProvider::Background);
        QTRY_VERIFY(!provider.refreshing());
        provider.collect();
        QCOMPARE(provider.pending(), 0);
        QCOMPARE(provider.info("alpha").battery, QString("83"));

        qputenv("TEST_REPLACED", "1");
        provider.refresh(DeviceInfoProvider::Background);
        QTRY_VERIFY(!provider.refreshing());
        QVERIFY(provider.info("alpha").battery.isEmpty());
        provider.collect();
        QTRY_COMPARE(changes.size(), 1);
        QCOMPARE(changes.first().first().toString(), QString("alpha"));
        changes.clear();
        provider.refresh();
        QTRY_VERIFY(!provider.refreshing());
        provider.collect();
        QTRY_COMPARE(changes.size(), 2);
    }

    void catalogNavigation()
    {
        auto &config = Config::getInstance();
        config.setBatchUiValue("Page", 0);
        BatchToolDialog dlg;
        dlg.show();
        auto sections = dlg.findChild<QTabBar *>("sections");
        auto apps = dlg.findChild<QTabBar *>("appPages");
        auto pages = dlg.findChild<QStackedWidget *>("operations");
        auto devices = dlg.findChild<QListWidget *>("devices");
        auto table = dlg.findChild<QTableView *>("catalogTable");
        auto apply = dlg.findChild<QPushButton *>("appActions");
        auto refresh = dlg.findChild<QPushButton *>("catalogRefresh");
        auto empty = dlg.findChild<QLabel *>("catalogEmpty");
        QTRY_COMPARE(devices->count(), 3);
        QCOMPARE(sections->count(), 3);
        sections->setCurrentIndex(1);
        QCOMPARE(pages->currentIndex(), 4);
        QVERIFY(empty->isVisible());
        QVERIFY(!apply->isEnabled() && !refresh->isEnabled());
        devices->item(0)->setCheckState(Qt::Checked);
        refresh->click();
        devices->item(0)->setCheckState(Qt::Unchecked);
        devices->item(1)->setCheckState(Qt::Checked);
        QTRY_COMPARE(table->model()->rowCount(), 4);
        QCOMPARE(table->model()->index(0, 6).data().toString(), QString("beta"));
        table->selectRow(2);
        const QPersistentModelIndex selected(table->currentIndex());
        config.setNickName("beta", "Secondary");
        QVERIFY(dlg.findChild<QComboBox *>("catalogDevice")->currentText().contains("Secondary"));
        QVERIFY(selected.isValid());
        auto provider = dlg.findChild<DeviceInfoProvider *>();
        provider->refresh(DeviceInfoProvider::Background);
        QTRY_VERIFY(!provider->refreshing());
        QVERIFY(selected.isValid());
        QCOMPARE(table->currentIndex(), QModelIndex(selected));
        qputenv("TEST_OFFLINE", "1");
        provider->refresh(DeviceInfoProvider::Background);
        QTRY_VERIFY(!provider->refreshing());
        QCOMPARE(table->model()->rowCount(), 0);
        QVERIFY(!apply->isEnabled());
        QVERIFY(empty->isVisible());
        devices->item(0)->setCheckState(Qt::Checked);
        refresh->click();
        apps->setCurrentIndex(1);
        QCOMPARE(pages->currentIndex(), 1);
        QVERIFY(dlg.findChild<QListWidget *>("files")->isVisible());
        QTest::qWait(220);
        QCOMPARE(table->model()->rowCount(), 0);
        apps->setCurrentIndex(2);
        QCOMPARE(pages->currentIndex(), 2);
        QVERIFY(dlg.findChild<QComboBox *>("packages")->isVisible());
        sections->setCurrentIndex(2);
        dlg.findChild<QComboBox *>("settingKey")->setCurrentIndex(2);
        sections->setCurrentIndex(1);
        apps->setCurrentIndex(0);
        refresh->click();
        dlg.close();
        QTest::qWait(280);
        QCOMPARE(table->model()->rowCount(), 0);
        QVERIFY(!refresh->isEnabled());
        dlg.show();
        QTRY_COMPARE(table->model()->rowCount(), 4);
        dlg.close();
        config.setBatchUiValue("Page", 0);
    }

    void exactCatalogActions()
    {
        BatchToolDialog dlg;
        dlg.show();
        auto devices = dlg.findChild<QListWidget *>("devices");
        dlg.findChild<QStackedWidget *>("operations")->setCurrentIndex(4);
        QTRY_COMPARE(devices->count(), 3);
        QVERIFY(QMetaObject::invokeMethod(&dlg, "onSelectAllDevices"));
        {
            auto panel = dlg.findChild<QWidget *>("installedApps");
            QVERIFY(panel);
            auto table = panel->findChild<QTableView *>("catalogTable");
            auto links = panel->findChild<QComboBox *>("catalogDevice");
            links->setCurrentIndex(2);
            auto model = table->model();
            QTRY_COMPARE(model->rowCount(), 8);
            table->clearSelection();
            for (int row = 0; row < model->rowCount(); ++row) {
                const auto id = model->index(row, 6).data().toString();
                const auto pkg = model->index(row, 1).data().toString();
                if ((id == "alpha" && pkg == "com.example.helper") || (id == "beta" && pkg == "com.example.helper.audio"))
                    table->selectionModel()->select(model->index(row, 0), QItemSelectionModel::Rows | QItemSelectionModel::Select);
            }
            QCOMPARE(table->selectionModel()->selectedRows().size(), 2);
            QTimer::singleShot(0, panel, [panel]() {
                auto menu = panel->findChild<QMenu *>();
                QVERIFY(menu);
                QTimer::singleShot(3500, menu, &QWidget::close);
                for (auto action : menu->actions()) {
                    if (action->text() == batch::actionName(batch::Action::Enable)) {
                        menu->setActiveAction(action);
                        QTest::keyClick(menu, Qt::Key_Return);
                        return;
                    }
                }
                QFAIL("No Enable action");
            });
            respond(&dlg, QDialogButtonBox::Yes);
            panel->findChild<QPushButton *>("appActions")->click();
        }
        QTRY_VERIFY(!dlg.isBusy());
        auto results = dlg.findChild<QTableView *>("results")->model();
        QCOMPARE(results->rowCount(), 2);
        QFile file(dir.filePath("commands"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto commands = file.readAll();
        QCOMPARE(commands.count("shell pm enable"), 2);
        QVERIFY(commands.contains("alpha shell pm enable --user 0 com.example.helper\n"));
        QVERIFY(commands.contains("beta shell pm enable --user 0 com.example.helper.audio\n"));
        QVERIFY(DeviceBook().entry("alpha").lastResult.contains(batch::actionName(batch::Action::Enable)));
    }
    void compareInventory()
    {
        qputenv("TEST_MATRIX", "1");
        QFile style(":/qss/psblack.css");
        QVERIFY(style.open(QIODevice::ReadOnly));
        qApp->setFont(QFont("Microsoft YaHei UI", 9));
        qApp->setStyleSheet(QString::fromLatin1(style.readAll()));
        QTranslator translator;
        QVERIFY(translator.load(QFINDTESTDATA("../../QtScrcpy/res/i18n/zh_CN.qm")));
        qApp->installTranslator(&translator);
        BatchToolDialog dlg;
        dlg.show();
        auto devices = dlg.findChild<QListWidget *>("devices");
        auto tabs = dlg.findChild<QStackedWidget *>("operations");
        tabs->setCurrentIndex(2);
        QTRY_COMPARE(devices->count(), 3);
        QVERIFY(QMetaObject::invokeMethod(&dlg, "onSelectAllDevices"));
        QTimer::singleShot(0, &dlg, [&]() {
            auto panel = dlg.findChild<QDialog *>("appComparison");
            QVERIFY(panel);
            QTimer::singleShot(12000, panel, &QDialog::reject);
            auto table = panel->findChild<QTableView *>("matrix");
            auto model = table->model();
            auto filter = panel->findChild<QComboBox *>("differenceFilter");
            auto baseline = panel->findChild<QComboBox *>("baseline");
            auto apply = panel->findChild<QPushButton *>("selectDifferences");
            QTRY_COMPARE(model->rowCount(), 3);
            QCOMPARE(model->columnCount(), 4);
            panel->resize(1020, 490);
            QTest::qWait(60);
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                panel->grab().save("version-matrix.png");
            filter->setCurrentIndex(2);
            QCOMPARE(model->rowCount(), 1);
            QCOMPARE(model->index(0, 1).data().toString(), QString("com.example.office"));
            QVERIFY(apply->isEnabled());
            filter->setCurrentIndex(3);
            QCOMPARE(model->index(0, 1).data().toString(), QString("com.example.notes"));
            QVERIFY(!apply->isEnabled());
            baseline->setCurrentIndex(1);
            QCOMPARE(model->index(0, 1).data().toString(), QString("com.example.office"));
            baseline->setCurrentIndex(0);
            filter->setCurrentIndex(4);
            QCOMPARE(model->rowCount(), 1);
            QCOMPARE(model->index(0, 1).data().toString(), QString("com.example.helper"));
            apply->click();
        });
        dlg.findChild<QPushButton *>("compareApps")->click();
        QCOMPARE(tabs->currentIndex(), 1);
        QCOMPARE(devices->item(0)->checkState(), Qt::Unchecked);
        QCOMPARE(devices->item(1)->checkState(), Qt::Checked);
        QVERIFY(!dlg.isBusy());
        if (batch::ApkInfo::supported()) {
            auto clearFilter = dlg.findChild<QPushButton *>("clearPackageFilter");
            QVERIFY(clearFilter->isVisible());
            QMimeData data;
            data.setUrls({ QUrl::fromLocalFile(QFINDTESTDATA("../../QtScrcpy/sndcpy/sndcpy.apk")) });
            QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&dlg, &enter);
            QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&dlg, &drop);
            auto execute = dlg.findChild<QPushButton *>("execute");
            QVERIFY(!execute->isEnabled());
            clearFilter->click();
            QVERIFY(execute->isEnabled());
        }
        tabs->setCurrentIndex(2);
        devices->item(0)->setCheckState(Qt::Checked);
        qputenv("TEST_CATALOG_FAIL", "1");
        QTimer::singleShot(0, &dlg, [&]() {
            auto panel = dlg.findChild<QDialog *>("appComparison");
            QVERIFY(panel);
            QTimer::singleShot(12000, panel, &QDialog::reject);
            auto model = panel->findChild<QTableView *>("matrix")->model();
            auto status = panel->findChild<QLabel *>("matrixStatus");
            QTRY_VERIFY(status->text().contains("beta"));
            QCOMPARE(model->rowCount(), 0);
            panel->findChild<QComboBox *>("differenceFilter")->setCurrentIndex(5);
            QCOMPARE(model->rowCount(), 5);
            QVERIFY(!panel->findChild<QPushButton *>("selectDifferences")->isEnabled());
            panel->reject();
        });
        dlg.findChild<QPushButton *>("compareApps")->click();
        qApp->removeTranslator(&translator);
        qApp->setStyleSheet({});
    }
    void resultVisibility()
    {
        auto &config = Config::getInstance();
        config.setBatchUiValue("ShowResults", true);
        {
            BatchToolDialog dlg;
            dlg.show();
            auto toggle = dlg.findChild<QPushButton *>("toggleResults");
            QVERIFY(toggle->isChecked());
            toggle->click();
            QVERIFY(!dlg.findChild<QTableView *>("results")->isVisible());
            dlg.close();
        }
        BatchToolDialog dlg;
        dlg.show();
        auto toggle = dlg.findChild<QPushButton *>("toggleResults");
        QVERIFY(!toggle->isChecked());
        auto devices = dlg.findChild<QListWidget *>("devices");
        QTRY_COMPARE(devices->count(), 3);
        devices->item(0)->setCheckState(Qt::Checked);
        dlg.findChild<QTabBar *>("sections")->setCurrentIndex(2);
        dlg.findChild<QPushButton *>("readSetting")->click();
        QTRY_VERIFY(!dlg.isBusy());
        auto table = dlg.findChild<QTableView *>("results");
        QVERIFY(!table->isVisible());
        QCOMPARE(table->model()->rowCount(), 1);
        toggle->click();
        QVERIFY(table->isVisible());
        dlg.close();
        config.setBatchUiValue("ShowResults", QVariant());
    }

    void layout()
    {
        QFile style(":/qss/psblack.css");
        QVERIFY(style.open(QIODevice::ReadOnly));
        qApp->setFont(QFont("Microsoft YaHei UI", 9));
        qApp->setStyleSheet(QString::fromLatin1(style.readAll()));
        QTranslator translator;
        QVERIFY(translator.load(QFINDTESTDATA("../../QtScrcpy/res/i18n/zh_CN.qm")));
        qApp->installTranslator(&translator);
        Config::getInstance().setBatchUiValue("DeviceBookV1", QVariantMap());
        Config::getInstance().setBatchUiValue("NtpServer", "ntp.aliyun.com");
        Config::getInstance().setNickName("alpha", QStringLiteral("测试机 01"));
        Config::getInstance().setNickName("beta", QStringLiteral("测试机 02"));
        QSettings dataStore(dir.filePath("stub.ini"), QSettings::IniFormat);
        dataStore.setValue("alpha/global/ntp_server", "ntp.aliyun.com");
        dataStore.setValue("beta/global/ntp_server", "time.example.org");
        dataStore.sync();
        BatchToolDialog dlg;
        dlg.show();
        QVERIFY(!(dlg.windowFlags() & Qt::WindowContextHelpButtonHint));
        auto tabs = dlg.findChild<QStackedWidget *>("operations");
        auto run = dlg.findChild<QPushButton *>("execute");
        auto cancel = dlg.findChild<QPushButton *>("cancelBatch");
        auto devices = dlg.findChild<QListWidget *>("devices");
        QTRY_COMPARE(devices->count(), 3);
        devices->item(0)->setCheckState(Qt::Checked);
        QFile fixture(QFINDTESTDATA("../../QtScrcpy/sndcpy/sndcpy.apk"));
        QVERIFY(fixture.exists());
        QMimeData data;
        data.setUrls({ QUrl::fromLocalFile(fixture.fileName()) });
        QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        tabs->setCurrentIndex(0);
        QApplication::sendEvent(&dlg, &enter);
        QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&dlg, &drop);
        dlg.findChild<QLineEdit *>("targetDirectory")->setText("/sdcard/Download/");
        dlg.findChild<QPushButton *>("execute")->click();
        QTRY_VERIFY(!dlg.isBusy());
        tabs->setCurrentIndex(3);
        devices->item(1)->setCheckState(Qt::Checked);
        dlg.findChild<QPushButton *>("readSetting")->click();
        QTRY_VERIFY(!dlg.isBusy());
        auto comparison = dlg.findChild<QTableWidget *>("settingComparison");
        QCOMPARE(comparison->rowCount(), 2);
        QCOMPARE(comparison->item(1, 5)->text(), QStringLiteral("不同"));
        for (auto size : { QSize(1040, 680), QSize(800, 540), QSize(911, 475) }) {
            dlg.resize(size);
            for (int i = 0; i < 4; ++i) {
                tabs->setCurrentIndex(i);
                QTest::qWait(45);
                QVERIFY(run->isVisibleTo(&dlg) && cancel->isVisibleTo(&dlg));
                QVERIFY(dlg.rect().contains(run->mapTo(&dlg, run->rect().bottomRight())));
                QVERIFY(dlg.rect().contains(cancel->mapTo(&dlg, cancel->rect().bottomRight())));
                QVERIFY(dlg.size().width() <= size.width() && dlg.size().height() <= size.height());
                if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                    dlg.grab().save(QString("batch-%1-%2.png").arg(size.width()).arg(i));
            }
        }

        auto resultsToggle = dlg.findChild<QPushButton *>("toggleResults");
        QVERIFY(resultsToggle->isChecked());
        resultsToggle->click();
        QVERIFY(!dlg.findChild<QTableView *>("results")->isVisible());
        dlg.findChild<QTabBar *>("sections")->setCurrentIndex(1);
        dlg.findChild<QTabBar *>("appPages")->setCurrentIndex(0);
        QCOMPARE(tabs->currentIndex(), 4);
        QVERIFY(!run->isVisible());
        dlg.resize(800, 540);
        {
            auto panel = dlg.findChild<QWidget *>("installedApps");
            QVERIFY(panel && panel->isVisible());
            auto table = panel->findChild<QTableView *>("catalogTable");
            auto search = panel->findChild<QLineEdit *>("catalogSearch");
            auto filter = panel->findChild<QComboBox *>("catalogFilter");
            auto model = table->model();
            QTRY_COMPARE(model->rowCount(), 4);
            filter->setCurrentIndex(3);
            QCOMPARE(model->rowCount(), 1);
            filter->setCurrentIndex(0);
            search->setText(QStringLiteral("设备助手"));
            QCOMPARE(model->rowCount(), 1);
            QCOMPARE(model->index(0, 1).data().toString(), QString("com.example.helper"));
            table->selectRow(0);
            panel->findChild<QPushButton *>("comparePackage")->click();
            QTRY_COMPARE(model->rowCount(), 2);
            QVERIFY(!table->isColumnHidden(6));
            QVERIFY(table->viewport()->rect().contains(table->visualRect(model->index(0, 6))));
            table->sortByColumn(2, Qt::DescendingOrder);
            QCOMPARE(model->index(0, 2).data().toString(), QString("110"));
            QCOMPARE(model->index(1, 2).data().toString(), QString("99"));
            search->clear();
            QCOMPARE(model->rowCount(), 8);
            for (int i = 0; i < 8; ++i) {
                if (model->index(i, 2).data().toString() == "110") {
                    table->selectRow(i);
                    break;
                }
            }
            auto path = panel->findChild<QLineEdit *>("appPath");
            QVERIFY(path && path->isReadOnly());
            QVERIFY(path->text().contains("base.apk"));
            auto more = panel->findChild<QPushButton *>("appMore");
            auto installer = panel->findChild<QLineEdit *>("appInstaller");
            QVERIFY(installer && !installer->isVisible());
            QTRY_VERIFY(!qvariant_cast<QIcon>(model->index(0, 0).data(Qt::DecorationRole)).isNull());
            QTRY_VERIFY(!qvariant_cast<QIcon>(model->index(1, 0).data(Qt::DecorationRole)).isNull());
            QTest::qWait(100);
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save("app-list-small.png");
            dlg.resize(1120, 735);
            QTest::qWait(60);
            auto title = panel->findChild<QLineEdit *>("appTitle");
            auto package = panel->findChild<QLineEdit *>("appPackage");
            auto status = panel->findChild<QLineEdit *>("appStatus");
            QVERIFY(title && package && status);
            QCOMPARE(title->text(), QStringLiteral("设备助手"));
            QCOMPARE(package->text(), QStringLiteral("com.example.helper"));
            QCOMPARE(status->text(), QStringLiteral("已启用"));
            QVERIFY(title->geometry().right() < package->geometry().left());
            QVERIFY(status->geometry().right() < status->parentWidget()->width());
            if (qEnvironmentVariableIsSet("TEST_SHOTS")) {
                dlg.grab().save("app-list.png");
                title->parentWidget()->grab().save("app-summary.png");
            }
            QTimer::singleShot(0, panel, [panel]() {
                auto inspector = panel->findChild<QDialog *>("appInspection");
                QVERIFY(inspector);
                QTimer::singleShot(8000, inspector, &QDialog::reject);
                auto perms = inspector->findChild<QTableWidget *>("permissions");
                auto fields = inspector->findChild<QTableWidget *>("metadata");
                QTRY_COMPARE(perms->rowCount(), 2);
                QVERIFY(fields->item(2, 1)->text().contains("MainActivity"));
                QVERIFY(fields->item(4, 1)->text().contains("arm64-v8a"));
                QCOMPARE(fields->item(5, 1)->text().size(), 64);
                inspector->resize(880, 585);
                QTest::qWait(50);
                if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                    inspector->grab().save("app-inspect.png");
                inspector->findChild<QLineEdit *>()->setText("camera");
                QVERIFY(!perms->isRowHidden(0));
                QVERIFY(perms->isRowHidden(1));
                inspector->accept();
            });
            table->doubleClicked(table->currentIndex());
            if (QApplication::platformName() == "offscreen") {
                panel->findChild<QAction *>("copyAppDetails")->trigger();
                const auto copied = QApplication::clipboard()->text();
                QVERIFY(copied.contains("com.android.vending"));
                QVERIFY(copied.contains(path->text()));
                QCOMPARE(copied.split('\n').size(), 16);
            }
            more->click();
            QTest::qWait(60);
            QVERIFY(installer->isVisible());
            QCOMPARE(installer->text(), QStringLiteral("com.android.vending"));
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save("app-list-more.png");
            more->click();
            QVERIFY(!installer->isVisible());
            search->setText(QStringLiteral("录音机"));
            QTRY_COMPARE(status->text(), QStringLiteral("已停用"));
            QCOMPARE(path->text(), QStringLiteral("—"));
            search->setText("no-such-package");
            QVERIFY(!title->isVisible());
            QVERIFY(panel->findChild<QLabel *>("catalogEmpty")->isVisible());
            QVERIFY(!panel->findChild<QAction *>("copyAppDetails")->isEnabled());
            search->clear();
            search->setText(QStringLiteral("系统设置"));
            dlg.resize(720, 490);
            QTest::qWait(50);
            QVERIFY(title->isVisible());
            QCOMPARE(title->text(), QStringLiteral("系统设置"));
            QVERIFY(title->geometry().right() < package->geometry().left());
            QVERIFY(package->geometry().right() < status->geometry().left());
            QVERIFY(path->text().endsWith("/base.apk"));
            QVERIFY(path->text().size() > 100);
            path->selectAll();
            QCOMPARE(path->selectedText(), path->text());
            search->clear();
            const auto csv = dir.filePath("apps.csv");
            QVERIFY(saveTableCsv(csv, "Apps", model, Qt::UserRole).isEmpty());
            QFile results(csv);
            QVERIFY(results.open(QIODevice::ReadOnly));
            auto content = results.readAll();
            QVERIFY(content.contains("9007199254740993"));
            QVERIFY(content.contains("设备助手"));
            QVERIFY(content.contains("/data/app/com.example.helper/base.apk"));
            search->setText(QStringLiteral("设备助手"));
            table->selectAll();
            panel->findChild<QPushButton *>("usePackages")->click();
        }
        QCOMPARE(tabs->currentIndex(), 2);
        resultsToggle->click();
        QVERIFY(dlg.findChild<QTableView *>("results")->isVisible());
        QCOMPARE(dlg.findChild<QComboBox *>("packages")->currentText(), QString("com.example.helper"));
        QCOMPARE(dlg.findChild<QComboBox *>("appAction")->currentIndex(), 0);
        dlg.resize(1040, 680);
        tabs->setCurrentIndex(1);
        if (batch::ApkInfo::supported()) {
            QVERIFY(dlg.findChild<QCheckBox *>("smartInstall")->isChecked());
            dlg.findChild<QPushButton *>("checkVersions")->click();
            QTRY_VERIFY(!dlg.isBusy());
            const auto results = dlg.findChild<QTableView *>("results")->model();
            QCOMPARE(results->rowCount(), 2);
            QVERIFY(results->index(0, 4).data().toString().contains(QStringLiteral("版本相同")));
            QVERIFY(results->index(1, 4).data().toString().contains(QStringLiteral("可升级")));
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save("apk-preview.png");
            run->click();
            QTRY_VERIFY(!dlg.isBusy());
            QCOMPARE(results->index(0, 3).data().toString(), QStringLiteral("已跳过"));
            QCOMPARE(results->index(1, 3).data().toString(), QStringLiteral("成功"));
        }
        tabs->setCurrentIndex(3);
        dlg.resize(1040, 680);
        QTimer::singleShot(0, &dlg, [&dlg]() {
            auto panel = dlg.findChild<QDialog *>("deviceManager");
            QVERIFY(panel);
            QTimer::singleShot(15000, panel, &QDialog::reject);
            auto table = panel->findChild<QTableWidget *>("savedDevices");
            table->selectAll();
            QTimer::singleShot(0, panel, []() {
                if (auto input = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                    input->setTextValue(QStringLiteral("实验室"));
                    input->accept();
                }
            });
            panel->findChild<QPushButton *>("setGroup")->click();
            QCOMPARE(table->item(0, 1)->text(), QStringLiteral("实验室"));
            QCOMPARE(table->item(1, 1)->text(), QStringLiteral("实验室"));
            QTimer::singleShot(0, panel, []() {
                if (auto input = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                    input->setTextValue(QStringLiteral("开发,安卓"));
                    input->accept();
                }
            });
            panel->findChild<QPushButton *>("setTags")->click();
            QVERIFY(table->item(0, 6)->text().contains(QStringLiteral("安卓")));
            QVERIFY(!table->item(0, 7)->text().isEmpty());
            table->clearSelection();
            // Favorites and last-seen times affect the order of the device manager.
            const auto rows = table->findItems("alpha", Qt::MatchExactly);
            QCOMPARE(rows.size(), 1);
            QCOMPARE(rows.first()->column(), 3);
            table->selectRow(rows.first()->row());
            panel->findChild<QPushButton *>("favorite")->click();
            QCOMPARE(table->item(0, 3)->text(), QString("alpha"));
            QTest::qWait(50);
            QVERIFY(table->viewport()->rect().contains(table->visualItemRect(table->item(0, 5))));
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                panel->grab().save("device-manager.png");
            panel->findChild<QPushButton *>("useDevices")->click();
        });
        dlg.findChild<QPushButton *>("manageDevices")->click();
        QCOMPARE(devices->item(0)->checkState(), Qt::Checked);
        QCOMPARE(devices->item(1)->checkState(), Qt::Unchecked);
        qputenv("TEST_PARTIAL", "1");
        QTimer::singleShot(0, &dlg, [&dlg]() {
            auto panel = dlg.findChild<QDialog *>("deviceInformation");
            QVERIFY(panel);
            QTimer::singleShot(15000, panel, &QDialog::reject);
            QVERIFY(!(panel->windowFlags() & Qt::WindowContextHelpButtonHint));
            auto save = panel->findChild<QPushButton *>("exportInfo");
            auto list = panel->findChild<QTableView *>("deviceSummary");
            auto search = panel->findChild<QLineEdit *>("infoSearch");
            auto details = panel->findChild<QTableWidget *>("deviceDetails");
            QTRY_VERIFY(save->isEnabled());
            auto model = list->model();
            QCOMPARE(model->rowCount(), 3);
            QCOMPARE(model->columnCount(), 25);
            QCOMPARE(model->index(0, 3).data().toString(), QString("192.0.2.12"));
            QCOMPARE(model->index(1, 4).data().toString(), QString("0%"));
            QCOMPARE(model->index(2, 5).data().toString(), BatchToolDialog::tr("Awaiting authorization"));
            QCOMPARE(details->item(0, 1)->text(), QString("ntp.aliyun.com"));
            QCOMPARE(details->item(1, 3)->text(), QString("zh-CN"));
            QVERIFY(details->viewport()->rect().contains(details->visualItemRect(details->item(0, 1))));
            if (panel->height() >= 510)
                QVERIFY(details->viewport()->rect().contains(details->visualItemRect(details->item(8, 3))));
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                panel->grab().save("device-info.png");
            panel->findChild<QPushButton *>("saveSnapshot")->click();
            auto compare = panel->findChild<QPushButton *>("compareSnapshots");
            QVERIFY(compare->isEnabled());
            QTimer::singleShot(0, panel, [panel]() {
                auto history = panel->findChild<QTableWidget *>("snapshotTable");
                QVERIFY(history);
                QTimer::singleShot(7000, history->window(), &QWidget::close);
                QCOMPARE(history->rowCount(), 23);
                history->window()->findChild<QCheckBox *>()->setChecked(true);
                QCOMPARE(history->rowCount(), 0);
                history->window()->close();
            });
            compare->click();
            search->setText("Redmi");
            QCOMPARE(model->rowCount(), 1);
            QCOMPARE(details->item(0, 1)->text(), QStringLiteral("—"));
            search->clear();
            list->selectRow(1);
            panel->findChild<QPushButton *>("refreshInfo")->click();
            QTRY_VERIFY(save->isEnabled());
            QCOMPARE(model->index(list->currentIndex().row(), 0).data().toString(), QString("beta"));
            qunsetenv("TEST_PARTIAL");
            panel->findChild<QPushButton *>("refreshInfo")->click();
            QTRY_VERIFY(save->isEnabled());
            search->setText("ntp.aliyun.com");
            QCOMPARE(model->rowCount(), 2);
            list->selectRow(1);
            panel->findChild<QPushButton *>("refreshInfo")->click();
            QTRY_VERIFY(save->isEnabled());
            QCOMPARE(model->index(list->currentIndex().row(), 0).data().toString(), QString("beta"));
            list->sortByColumn(4, Qt::DescendingOrder);
            QCOMPARE(model->index(0, 4).data().toString(), QString("100%"));
            search->setText("not-present");
            QCOMPARE(model->rowCount(), 0);
            QVERIFY(!save->isEnabled());
            QVERIFY(!panel->findChild<QPushButton *>("copyInfo")->isEnabled());
            panel->accept();
        });
        dlg.findChild<QPushButton *>("showDeviceInfo")->click();
        dlg.close();
        LanScanDialog lan;
        lan.show();
        QVERIFY(!(lan.windowFlags() & Qt::WindowContextHelpButtonHint));
        auto session = new LanSession(&lan);
        QVERIFY(QMetaObject::invokeMethod(&lan, "attachSession", Q_ARG(LanSession *, session)));
        session->candidate("192.0.2.1:5555", "Pixel 8", "ADB", false);
        session->candidate("192.0.2.2:5555", "Test device", "mDNS", false);
        session->candidate("192.0.2.3:5555", "", "TCP", false);
        session->candidate("192.0.2.4:37213", "Pixel 7", "mDNS", true);
        session->progress(4, 4, 0);
        session->finished();
        auto advanced = lan.findChild<QPushButton *>("advancedOptions");
        advanced->setFocus();
        QTest::qWait(80);
        QStyleOptionButton opt;
        opt.initFrom(advanced);
        auto space = advanced->style()->subElementRect(QStyle::SE_PushButtonContents, &opt, advanced);
        QVERIFY(space.width() >= advanced->fontMetrics().horizontalAdvance(advanced->text()));
        if (qEnvironmentVariableIsSet("TEST_SHOTS"))
            lan.grab().save("lan.png");
        advanced->click();
        QTest::qWait(60);
        opt.state |= QStyle::State_HasFocus | QStyle::State_On | QStyle::State_Sunken;
        QCOMPARE(advanced->style()->subElementRect(QStyle::SE_PushButtonContents, &opt, advanced), space);
        if (qEnvironmentVariableIsSet("TEST_SHOTS"))
            lan.grab().save("lan-expanded.png");
        lan.close();
    }

private:
    void respond(QWidget *parent, QDialogButtonBox::StandardButton button)
    {
        auto timer = new QTimer(parent);
        connect(timer, &QTimer::timeout, parent, [timer, button]() {
            auto modal = QApplication::activeModalWidget();
            auto box = modal ? modal->findChild<QDialogButtonBox *>() : nullptr;
            if (!box)
                return;
            timer->stop();
            timer->deleteLater();
            box->button(button)->click();
        });
        timer->start(15);
    }
};

QTEST_MAIN(ToolTests)
#include "test_tools.moc"
