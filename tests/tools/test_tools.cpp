#include "apkexport.h"
#include "apklibrary.h"
#include "appcatalog.h"
#include "appinspection.h"
#include "batchtask.h"
#include "batchtooldialog.h"
#include "config.h"
#include "filetransfer.h"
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
#include <QTreeView>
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
                          "TEST_SLOW_FILES",
                          "TEST_PUSH_FAIL",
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

    void apkHistory()
    {
        auto &config = Config::getInstance();
        config.setBatchUiValue("ApkHistory", QStringList());
        config.setBatchUiValue("DeviceBookV1", QVariantMap());
        const auto apk = dir.filePath(QStringLiteral("上次安装 & demo.apk"));
        QVERIFY(QFile::copy(QFINDTESTDATA("../../QtScrcpy/sndcpy/sndcpy.apk"), apk));
        auto history = [&config]() { return config.getBatchUiValue("ApkHistory").toStringList(); };
        {
            BatchToolDialog dlg;
            dlg.show();
            auto *devices = dlg.findChild<QListWidget *>("devices");
            auto *pages = dlg.findChild<QStackedWidget *>("operations");
            auto *recent = dlg.findChild<QPushButton *>("recentApks");
            auto *run = dlg.findChild<QPushButton *>("execute");
            QTRY_VERIFY(devices->count() >= 2);
            devices->item(0)->setCheckState(Qt::Checked);
            devices->item(1)->setCheckState(Qt::Checked);
            pages->setCurrentIndex(0);
            QVERIFY(!recent->isVisible());
            pages->setCurrentIndex(1);
            QVERIFY(recent->isVisible());
            QVERIFY(!dlg.findChild<QCheckBox *>("smartInstall")->isChecked());
            QMimeData data;
            data.setUrls({QUrl::fromLocalFile(apk)});
            QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&dlg, &enter);
            QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&dlg, &drop);
            QVERIFY(run->isEnabled());
            QVERIFY(history().isEmpty());
            if (batch::ApkInfo::supported()) {
                dlg.findChild<QPushButton *>("checkVersions")->click();
                QTRY_VERIFY(!dlg.isBusy());
                QVERIFY(history().isEmpty());
            }
            qputenv("TEST_FAILURE", "1");
            run->click();
            QTRY_VERIFY(!dlg.isBusy());
            qunsetenv("TEST_FAILURE");
            QVERIFY(history().isEmpty());
            run->click();
            QTRY_VERIFY(!dlg.isBusy());
            QCOMPARE(history(), QStringList{apk});
        }
        BatchToolDialog dlg;
        dlg.show();
        dlg.findChild<QStackedWidget *>("operations")->setCurrentIndex(1);
        auto *menu = dlg.findChild<QPushButton *>("recentApks")->menu();
        auto *files = dlg.findChild<QListWidget *>("files");
        QVERIFY(files->count() == 0);
        menu->aboutToShow();
        QCOMPARE(menu->actions().first()->data().toString(), apk);
        menu->actions().first()->trigger();
        menu->actions().first()->trigger();
        QCOMPARE(files->count(), 1);
        QCOMPARE(files->item(0)->data(Qt::UserRole).toString(), apk);
        QVERIFY(!dlg.isBusy());
        QVERIFY(QFile::remove(apk));
        menu->aboutToShow();
        QVERIFY(!menu->actions().first()->isEnabled());
        auto *prune = menu->findChild<QAction *>("pruneApkHistory");
        QVERIFY(prune);
        prune->trigger();
        QVERIFY(history().isEmpty());
        config.setBatchUiValue("ApkHistory", QStringList{QFINDTESTDATA("../../QtScrcpy/sndcpy/sndcpy.apk")});
        menu->aboutToShow();
        auto *clear = menu->findChild<QAction *>("clearApkHistory");
        QVERIFY(clear);
        clear->trigger();
        QVERIFY(history().isEmpty());
    }

    void apkLibrary()
    {
        using batch::ApkLibrary;
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto a = folder.filePath("one.apk");
        const auto b = folder.filePath("two.APK");
        const auto moved = folder.filePath("new.apk");
        const auto fixture = QFINDTESTDATA("../../QtScrcpy/sndcpy/sndcpy.apk");
        QVERIFY(QFile::copy(fixture, a));
        QVERIFY(QFile::copy(fixture, b));
        QVERIFY(QFile::copy(fixture, folder.filePath("readme.txt")));
        QVERIFY(QDir(folder.path()).mkdir("old"));
        QVERIFY(QFile::copy(fixture, folder.filePath("old/backup.apk")));
        ApkLibrary::bindFolder(folder.path());
        ApkLibrary::bindFolder(folder.path());
        QCOMPARE(ApkLibrary::folders(), QStringList{folder.path()});
        const auto source = "dir:" + folder.path();
        QCOMPARE(ApkLibrary::entries(source).size(), 2);
        QVERIFY(!ApkLibrary::saveGroup({}, "  ", {a}));
        QVERIFY(!ApkLibrary::saveGroup({}, "New", {}));
        QVERIFY(ApkLibrary::saveGroup({}, "Daily", {a, a, b}));
        QVERIFY(!ApkLibrary::saveGroup({}, "Daily", {b}));
        QCOMPARE(ApkLibrary::entries("group:Daily").size(), 2);
        QVERIFY(ApkLibrary::saveGroup("Daily", "Basic", {a}));
        QVERIFY(ApkLibrary::entries("group:Daily").isEmpty());
        ApkLibrary::setFavorites({a, b, a});
        ApkLibrary::setHistory({a});
        QVERIFY(QFile::rename(a, moved));
        QVERIFY(!ApkLibrary::available(a));
        ApkLibrary::relocate(a, moved);
        QCOMPARE(ApkLibrary::entries("favorites"), (QStringList{moved, b}));
        QCOMPARE(ApkLibrary::entries("group:Basic"), QStringList{moved});
        QCOMPARE(ApkLibrary::entries("history"), QStringList{moved});
        QVERIFY(ApkLibrary::entries(source).contains(moved));
        ApkLibrary::setFavorites({});
        ApkLibrary::removeGroup("Basic");
        ApkLibrary::unbindFolder(folder.path());
        ApkLibrary::setHistory({});
        QVERIFY(QFile::exists(moved) && QFile::exists(b));
    }

    void apkPicker()
    {
        using batch::ApkLibrary;
        auto &config = Config::getInstance();
        config.setBatchUiValue("ShowApkPicker", true);
        config.setBatchUiValue("ApkSource", "favorites");
        config.setBatchUiValue("ShowResults", false);
        config.setBatchUiValue("DeviceBookV1", QVariantMap());
        QTemporaryDir library;
        QVERIFY(library.isValid());
        QStringList paths;
        for (const QString &name : QStringList{"文件管理器.apk", "输入法.apk", "浏览器.apk", "扫码工具.apk",
                                              "设备检测.apk", "日志助手.apk", "办公套件.apk", "远程协助.apk"}) {
            const auto path = library.filePath(name);
            QVERIFY(QFile::copy(QFINDTESTDATA("../../QtScrcpy/sndcpy/sndcpy.apk"), path));
            paths << path;
        }
        ApkLibrary::setFavorites(paths);
        ApkLibrary::setHistory(paths.mid(2, 3));
        ApkLibrary::bindFolder(library.path());
        const auto originalFont = qApp->font();
        qApp->setFont(QFont("Microsoft YaHei UI", 9));
        QFile style(":/qss/psblack.css");
        QVERIFY(style.open(QIODevice::ReadOnly));
        qApp->setStyleSheet(QString::fromLatin1(style.readAll()));
        QTranslator translator;
        QVERIFY(translator.load(QFINDTESTDATA("../../QtScrcpy/res/i18n/zh_CN.qm")));
        qApp->installTranslator(&translator);
        {
            BatchToolDialog dlg;
            dlg.resize(1110, 720);
            dlg.show();
            auto *pages = dlg.findChild<QStackedWidget *>("operations");
            auto *devices = dlg.findChild<QListWidget *>("devices");
            QTRY_VERIFY(devices->count() >= 2);
            devices->item(0)->setCheckState(Qt::Checked);
            devices->item(1)->setCheckState(Qt::Checked);
            pages->setCurrentIndex(1);
            auto *source = dlg.findChild<QComboBox *>("apkSource");
            auto *pick = dlg.findChild<QListWidget *>("apkChoices");
            auto *queue = dlg.findChild<QListWidget *>("files");
            auto *add = dlg.findChild<QPushButton *>("addPickedApks");
            auto *toggle = dlg.findChild<QPushButton *>("toggleApkPicker");
            auto *save = dlg.findChild<QPushButton *>("saveApkGroup");
            auto *fav = dlg.findChild<QPushButton *>("favoriteApks");
            auto *quick = dlg.findChild<QPushButton *>("recentApks")->menu();
            auto *manage = dlg.findChild<QPushButton *>("manageApks")->menu();
            QTRY_VERIFY(pick->isVisible());
            QCOMPARE(pick->count(), 8);
            QVERIFY(!add->isEnabled() && !save->isEnabled());
            QTest::qWait(120);
            const auto first = pick->visualItemRect(pick->item(0));
            QVERIFY(!first.isEmpty());
            QTest::mouseClick(pick->viewport(), Qt::LeftButton, Qt::NoModifier, first.center());
            QCOMPARE(pick->item(0)->checkState(), Qt::Checked);
            pick->item(1)->setCheckState(Qt::Checked);
            pick->item(2)->setCheckState(Qt::Checked);
            QCOMPARE(queue->count(), 0);
            QVERIFY(add->isEnabled());
            add->click();
            QCOMPARE(queue->count(), 3);
            QVERIFY(!dlg.isBusy() && save->isEnabled());
            QVERIFY(!add->isEnabled());
            QVERIFY(!(pick->item(0)->flags() & Qt::ItemIsEnabled));
            QTimer::singleShot(0, &dlg, [&dlg]() {
                auto *edit = dlg.findChild<QDialog *>("apkGroupEditor");
                QVERIFY(edit);
                QTimer::singleShot(5000, edit, &QDialog::reject);
                edit->findChild<QLineEdit *>("apkGroupName")->setText("新机必装");
                edit->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            });
            save->click();
            QCOMPARE(ApkLibrary::entries("group:新机必装").size(), 3);
            QVERIFY(QMetaObject::invokeMethod(&dlg, "onClearFiles"));
            quick->aboutToShow();
            QCOMPARE(quick->actions().first()->data().toString(), QString("group:新机必装"));
            quick->actions().first()->trigger();
            quick->actions().first()->trigger();
            QCOMPARE(queue->count(), 3);
            QVERIFY(!dlg.isBusy());
            manage->aboutToShow();
            auto *editAction = manage->findChild<QAction *>("editApkGroup");
            QVERIFY(editAction);
            QTimer::singleShot(0, &dlg, [&dlg]() {
                auto *edit = dlg.findChild<QDialog *>("apkGroupEditor");
                QVERIFY(edit);
                QTimer::singleShot(5000, edit, &QDialog::reject);
                edit->findChild<QLineEdit *>("apkGroupName")->setText("基础工具");
                edit->findChild<QListWidget *>("apkGroupFiles")->setCurrentRow(0);
                edit->findChild<QPushButton *>("removeGroupFiles")->click();
                edit->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
            });
            editAction->trigger();
            QCOMPARE(ApkLibrary::entries("group:基础工具").size(), 2);
            QVERIFY(ApkLibrary::entries("group:新机必装").isEmpty());
            source->setCurrentIndex(source->findData("history"));
            dlg.findChild<QPushButton *>("selectApks")->click();
            add->click();
            QCOMPARE(queue->count(), 5);
            source->setCurrentIndex(source->findData("favorites"));
            pick->item(5)->setCheckState(Qt::Checked);
            pick->item(6)->setCheckState(Qt::Checked);
            queue->setCurrentRow(0);
            QTest::qWait(100);
            QCOMPARE(pick->visualItemRect(pick->item(0)).width(), pick->gridSize().width());
            QVERIFY(pick->viewport()->rect().contains(pick->visualItemRect(pick->item(7))));
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save("apk-multi.png");
            ApkLibrary::setFavorites({});
            fav->click();
            QCOMPARE(ApkLibrary::entries("favorites"), QStringList{paths.first()});
            source->setCurrentIndex(source->findData("dir:" + library.path()));
            QCOMPARE(pick->count(), 8);
            QVERIFY(QFile::remove(paths.last()));
            auto *refresh = dlg.findChild<QPushButton *>("refreshApks");
            if (batch::ApkInfo::supported()) {
                auto *firstApk = queue->item(0);
                const auto metadata = [firstApk]() { return firstApk->data(Qt::UserRole + 1).value<batch::ApkInfo>(); };
                QVERIFY(metadata().valid());
                QFile replacement(paths.first());
                QVERIFY(replacement.open(QIODevice::WriteOnly | QIODevice::Truncate));
                replacement.close();
                refresh->click();
                QVERIFY(!metadata().valid());
                QVERIFY(replacement.remove());
                QVERIFY(QFile::copy(QFINDTESTDATA("../../QtScrcpy/sndcpy/sndcpy.apk"), paths.first()));
                refresh->click();
                QVERIFY(metadata().unchanged(paths.first()));
                QCOMPARE(queue->item(0), firstApk);
                QCOMPARE(queue->count(), 5);
            }
            refresh->click();
            QCOMPARE(pick->count(), 7);
            add->click();
            QCOMPARE(queue->count(), 7);
            QVERIFY(!dlg.isBusy());
            toggle->click();
            QVERIFY(!pick->isVisible());
            toggle->click();
            dlg.resize(800, 540);
            QTest::qWait(80);
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save("apk-compact.png");
            QVERIFY(pick->isVisible());
            QVERIFY(dlg.rect().contains(add->mapTo(&dlg, add->rect().bottomRight())));
            pick->scrollToBottom();
            QTRY_VERIFY(pick->viewport()->rect().intersects(pick->visualItemRect(pick->item(6))));
        }
        {
            BatchToolDialog restored;
            restored.show();
            restored.findChild<QStackedWidget *>("operations")->setCurrentIndex(1);
            auto *source = restored.findChild<QComboBox *>("apkSource");
            QVERIFY(source->findData("group:基础工具") >= 0);
            QCOMPARE(source->currentData().toString(), "dir:" + library.path());
            QCOMPARE(restored.findChild<QListWidget *>("files")->count(), 0);
            QCOMPARE(restored.findChild<QListWidget *>("apkChoices")->count(), 7);
        }
        qApp->removeTranslator(&translator);
        qApp->setStyleSheet({});
        qApp->setFont(originalFont);
        ApkLibrary::unbindFolder(library.path());
        ApkLibrary::setHistory({});
        ApkLibrary::setFavorites({});
        ApkLibrary::removeGroup("基础工具");
        config.setBatchUiValue("ApkSource", QString());
        config.setBatchUiValue("ShowResults", QVariant());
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
        QCOMPARE(sections->count(), 5);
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
        sections->setCurrentIndex(4);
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
        dlg.findChild<QTabBar *>("sections")->setCurrentIndex(4);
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

    void cancelLargeQueue()
    {
        using namespace batch;
        Scheduler scheduler;
        QVector<Task> tasks;
        for (int i = 0; i < 5000; ++i) {
            Task t;
            t.id = i + 1;
            t.serial = QString("fixture-%1").arg(i);
            t.action = Action::ForceStop;
            t.target = "com.example.demo";
            tasks.append(t);
        }
        QSet<quint64> completed;
        connect(&scheduler, &Scheduler::settled, this, [&](quint64 id, State, const QString &, const QString &) { completed.insert(id); });
        QSignalSpy ended(&scheduler, &Scheduler::finished);
        qputenv("TEST_SLOW", "1");
        scheduler.start(tasks, 1);
        scheduler.cancel();
        QTRY_COMPARE(ended.size(), 1);
        QCOMPARE(scheduler.done(), 5000);
        QCOMPARE(completed.size(), 5000);
        QVERIFY(!scheduler.busy() && !scheduler.canceling());
        qunsetenv("TEST_SLOW");
        scheduler.start(tasks.mid(0, 1), 1);
        QTRY_COMPARE(ended.size(), 2);
        QCOMPARE(scheduler.count(State::Success), 1);
    }

    void auditDuplicateLinks()
    {
        using namespace batch;
        QSettings data(dir.filePath("stub.ini"), QSettings::IniFormat);
        data.setValue("wireless", true);
        data.sync();
        qputenv("TEST_SAME_DEVICE", "1");
        DeviceInfoProvider provider(this);
        provider.refresh();
        QTRY_VERIFY(!provider.refreshing());
        DeviceAudit audit(this);
        audit.start({ provider.info("alpha"), provider.info("192.0.2.19:5555") }, AuditProfile(), 2);
        QTRY_VERIFY(!audit.busy());
        QCOMPARE(audit.rows().size(), 2);
        QVERIFY(audit.rows()[1].value("duplicate").contains("alpha"));
        QCOMPARE(int(audit.rows()[1].status()), int(Health::Warning));
    }
    void auditThresholds()
    {
        using namespace batch;
        AuditProfile rules;
        rules.time = rules.network = rules.settings = false;
        QCOMPARE(AuditProfile::load(rules.save()).save(), rules.save());
        const auto script = DeviceAudit::command(rules);
        QVERIFY(!script.contains("settings") && !script.contains("pm list") && script.contains("dumpsys battery"));
        auto evaluate = [&](int level, int temp, int free) {
            AuditRow row;
            DeviceAudit::evaluate(
                row,
                rules,
                QString("__qsc_audit__\nlevel: %1\nscale: 100\ntemperature: %2\nMemTotal: 4194304 kB\n"
                        "MemAvailable: 262144 kB\n/dev/test 4194304 2097152 %3 50% /data\n__qsc_done__")
                    .arg(level)
                    .arg(temp)
                    .arg(free),
                0,
                100);
            return row;
        };
        QCOMPARE(int(evaluate(20, 450, 1048576).status()), int(Health::Normal));
        QCOMPARE(int(evaluate(19, 450, 1048576).status()), int(Health::Warning));
        QCOMPARE(int(evaluate(9, 450, 1048576).status()), int(Health::Error));
        QCOMPARE(int(evaluate(20, 500, 1048576).status()), int(Health::Error));
        QCOMPARE(int(evaluate(20, 450, 1048575).status()), int(Health::Warning));
        QCOMPARE(int(evaluate(20, 450, 0).status()), int(Health::Error));
        QCOMPARE(int(evaluate(120, 450, 1048576).status()), int(Health::Unknown));
        rules.hardware = false;
        rules.time = true;
        AuditRow slow;
        DeviceAudit::evaluate(slow, rules, "__qsc_audit__\nntp=null\nautomatic=1\nzone=UTC\nclock=1700000000\n__qsc_done__", 0, 6000);
        QCOMPARE(int(slow.status()), int(Health::Unknown));
        QVERIFY(slow.value("clock") == healthName(Health::Unknown));
        rules.package = "com.demo; touch bad";
        QVERIFY(!rules.validationError().isEmpty());
        QVERIFY(DeviceAudit::command(rules).isEmpty());
        rules.package = "com.example.helper";
        rules.time = false;
        rules.version = "2.4";
        QVERIFY(!rules.validationError().isEmpty());
        rules.version.clear();
        AuditRow incomplete;
        DeviceAudit::evaluate(incomplete, rules, "__qsc_audit__\n__installed__\n__installed_ok__\n__qsc_done__", 0, 100);
        QCOMPARE(int(incomplete.status()), int(Health::Unknown));
        QVERIFY(incomplete.value("missing").isEmpty());
    }

    void auditLifecycle()
    {
        using namespace batch;
        DeviceInfoProvider provider(this);
        provider.refresh();
        QTRY_VERIFY(!provider.refreshing());
        const auto alpha = provider.info("alpha"), beta = provider.info("beta");
        DeviceAudit audit(this);
        QSignalSpy finished(&audit, &DeviceAudit::finished);
        AuditProfile p;
        p.package = "com.example.helper";
        p.version = "110";
        p.ntp = "ntp.aliyun.com";
        audit.start({ alpha, beta, alpha, provider.info("other") }, p, 1);
        QVERIFY(audit.busy());
        audit.start({ alpha }, p, 2);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(audit.rows().size(), 3);
        QCOMPARE(int(audit.rows()[0].status()), int(Health::Normal));
        QCOMPARE(int(audit.rows()[1].status()), int(Health::Warning));
        QCOMPARE(int(audit.rows()[2].status()), int(Health::Error));
        QCOMPARE(audit.rows()[1].value("version"), QString("99"));
        QCOMPARE(audit.rows()[1].value("app"), BatchToolDialog::tr("App disabled"));
        QCOMPARE(audit.rows()[0].value("network"), QString("192.0.2.8"));
        QFile report(dir.filePath("checks.csv"));
        QVERIFY(audit.saveCsv(report.fileName(), { 1 }).isEmpty());
        QVERIFY(report.open(QIODevice::ReadOnly));
        const auto csv = report.readAll();
        QVERIFY(csv.contains("beta") && csv.contains("com.example.helper") && csv.contains("time.example.org"));
        QVERIFY(!csv.contains("alpha") && !csv.contains("ntp.aliyun.com\",\"Normal"));
        report.close();
        QVERIFY(!audit.saveCsv(report.fileName(), {}).isEmpty());
        p.version.clear();
        audit.start({ alpha, beta }, p, 2);
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(int(audit.rows()[0].status()), int(Health::Warning));
        p.package = "com.example.hel";
        audit.start({ alpha }, p, 1);
        QTRY_COMPARE(finished.size(), 3);
        QCOMPARE(int(audit.rows()[0].status()), int(Health::Error));
        QVERIFY(!audit.rows()[0].value("missing").isEmpty());
        qputenv("TEST_OFFLINE", "1");
        qputenv("TEST_REPLACED", "1");
        audit.start({ alpha, beta }, p, 2);
        QTRY_COMPARE(finished.size(), 4);
        QCOMPARE(int(audit.rows()[0].status()), int(Health::Unknown));
        QCOMPARE(int(audit.rows()[1].status()), int(Health::Error));
        QVERIFY(audit.rows()[0].value("battery").isEmpty());
        qunsetenv("TEST_REPLACED");
        qunsetenv("TEST_OFFLINE");
        qputenv("TEST_PARTIAL", "1");
        audit.start({ alpha }, p, 2);
        QTRY_COMPARE(finished.size(), 5);
        QCOMPARE(int(audit.rows()[0].status()), int(Health::Unknown));
        qunsetenv("TEST_PARTIAL");
        qputenv("TEST_SLOW", "1");
        audit.start({ alpha, beta }, p, 1);
        QTest::qWait(180);
        audit.cancel();
        audit.cancel();
        QCOMPARE(finished.size(), 6);
        QVERIFY(!audit.busy() && audit.canceled());
        for (const auto &row : audit.rows())
            QCOMPARE(int(row.status()), int(Health::Unknown));
        qunsetenv("TEST_SLOW");
        audit.start({ alpha }, AuditProfile(), 1);
        QTRY_COMPARE(finished.size(), 7);
        QVERIFY(!audit.canceled());
        QCOMPARE(int(audit.rows().first().status()), int(Health::Normal));
        QVERIFY(!QFile::exists(dir.filePath("commands")));
    }

    void auditNavigation()
    {
        auto &config = Config::getInstance();
        batch::AuditProfile rules;
        rules.package = "com.example.helper";
        rules.version = "110";
        rules.ntp = "ntp.aliyun.com";
        config.setBatchUiValue("AuditRulesV1", rules.save());
        BatchToolDialog dlg;
        dlg.show();
        auto devices = dlg.findChild<QListWidget *>("devices");
        auto sections = dlg.findChild<QTabBar *>("sections");
        auto pages = dlg.findChild<QStackedWidget *>("operations");
        auto run = dlg.findChild<QPushButton *>("execute");
        auto table = dlg.findChild<QTableWidget *>("auditTable");
        auto filter = dlg.findChild<QComboBox *>("auditFilter");
        auto issue = dlg.findChild<QComboBox *>("auditIssue");
        auto review = dlg.findChild<QPushButton *>("auditReview");
        QTRY_COMPARE(devices->count(), 3);
        sections->setCurrentIndex(3);
        QCOMPARE(pages->currentIndex(), 5);
        QVERIFY(!run->isEnabled());
        dlg.findChild<QComboBox *>("auditScope")->setCurrentIndex(1);
        run->click();
        QVERIFY(dlg.isBusy());
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(table->rowCount(), 3);
        filter->setCurrentIndex(1);
        QVERIFY(table->isRowHidden(0) && !table->isRowHidden(1) && !table->isRowHidden(2));
        issue->setCurrentIndex(issue->findData("auto_time"));
        QVERIFY(issue->currentIndex() >= 0);
        review->click();
        QCOMPARE(pages->currentIndex(), 3);
        QCOMPARE(dlg.findChild<QComboBox *>("settingKey")->currentData().toString(), QString("auto_time"));
        QCOMPARE(dlg.findChild<QLineEdit *>("settingValue")->text(), QString("1"));
        QCOMPARE(devices->item(0)->checkState(), Qt::Unchecked);
        QCOMPARE(devices->item(1)->checkState(), Qt::Checked);
        QVERIFY(!QFile::exists(dir.filePath("commands")));
        respond(&dlg, QDialogButtonBox::Yes);
        run->click();
        QTRY_VERIFY(!dlg.isBusy());
        sections->setCurrentIndex(3);
        dlg.findChild<QComboBox *>("auditScope")->setCurrentIndex(0);
        dlg.findChild<QPushButton *>("auditRepeat")->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(table->rowCount(), 3);
        QCOMPARE(issue->findData("auto_time"), -1);
        issue->setCurrentIndex(issue->findData("app"));
        QVERIFY(issue->currentIndex() >= 0);
        review->click();
        QCOMPARE(pages->currentIndex(), 2);
        QCOMPARE(dlg.findChild<QComboBox *>("packages")->currentText(), rules.package);
        sections->setCurrentIndex(3);
        issue->setCurrentIndex(issue->findData("version"));
        review->click();
        QCOMPARE(pages->currentIndex(), 1);
        sections->setCurrentIndex(3);
        run->click();
        dlg.findChild<QPushButton *>("cancelBatch")->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(table->rowCount(), 1);
        QVERIFY(dlg.findChild<batch::DeviceAudit *>()->canceled());
        config.setBatchUiValue("AuditRulesV1", QVariantMap());
    }
    void filePaths()
    {
        using namespace batch;
        QVector<FileEntry> entries;
        const QByteArray end("QSCEND\0", 7);
        const QByteArray stamp("81a4 12 1722922222 1 27\r\n");
        auto listing = [&](const QByteArray &name) { return "./" + name + QByteArray("\0\0", 2) + stamp; };
        QVERIFY(files::parseList(end, entries));
        QVERIFY(entries.isEmpty());
        const auto page = listing("费用 'A'.txt") + listing("example") + end;
        QVERIFY(files::parseList(page, entries));
        QCOMPARE(entries.size(), 2);
        QCOMPARE(entries.first().name, QStringLiteral("费用 'A'.txt"));
        QVERIFY(entries.first().regular && !entries.first().directory);
        QVERIFY(!files::parseList(page.left(page.size() - 1), entries));
        QVERIFY(entries.isEmpty());
        QVERIFY(!files::parseList(listing("../escape") + end, entries, true));
        QVERIFY(!files::parseList(listing("/abs") + end, entries, true));
        QVERIFY(!files::parseList(listing("a/b") + end, entries));
        QVERIFY(files::parseList(listing("a/b") + end, entries, true));
        QVERIFY(!files::parseList(listing("name") + listing("name") + end, entries));
        QVERIFY(!files::validName("a\nb"));
        QVERIFY(!files::validName("a\\b"));
        QVERIFY(!files::validPath("/sdcard//test"));
#ifdef Q_OS_WIN
        QVERIFY(!files::localName("COM1.txt"));
        QVERIFY(!files::localName("name:ads"));
#endif
        Task t;
        t.serial = "alpha";
        t.action = Action::Remove;
        t.fileStamp = "41f9 0 1 1 27";
        t.folder = true;
        for (const auto &path : { "/", "/sdcard", "/storage/emulated/0", "/data/local/tmp", "/sdcard/a/../b", "/system/bin/sh" }) {
            t.target = path;
            QVERIFY(!t.validationError().isEmpty());
        }
        t.target = "/sdcard/Download/test";
        QVERIFY(t.validationError().isEmpty());
        t.action = Action::Rename;
        t.directory = "/sdcard/other";
        QVERIFY(!t.validationError().isEmpty());
        t.directory = "/sdcard/Download/新'名称";
        QVERIFY(t.validationError().isEmpty());
        t.fileStamp = "bad";
        QVERIFY(!t.validationError().isEmpty());
    }

    void fileJobs()
    {
        using namespace batch;
        QTemporaryDir local;
        QVERIFY(local.isValid());
        QVERIFY(QDir().mkpath(local.filePath("a/empty")));
        QFile file(local.filePath("a/data.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("sample"), qint64(6));
        file.close();
        Task t;
        t.id = 75;
        t.action = Action::Upload;
        t.serial = "alpha";
        t.target = local.filePath("a");
        t.fileStamp = files::localStamp(QFileInfo(t.target));
        t.directory = "/sdcard/Download/a";
        t.folder = true;
        Scheduler scheduler;
        QSignalSpy progress(&scheduler, &Scheduler::transferred);
        scheduler.start({ t }, 1);
        QTRY_VERIFY(!scheduler.busy());
        QCOMPARE(scheduler.count(State::Success), 1);
        QVERIFY(progress.size() >= 2);
        QCOMPARE(progress.last().at(1).toLongLong(), 6);
        QCOMPARE(progress.last().at(3).toInt(), 1);
        qputenv("TEST_SLOW_FILES", "1");
        scheduler.start({ t }, 1);
        auto log = [this]() {
            QFile trace(dir.filePath("commands"));
            return trace.open(QIODevice::ReadOnly) ? trace.readAll() : QByteArray();
        };
        QTRY_COMPARE(log().count("alpha push "), 2);
        scheduler.cancel();
        QTRY_VERIFY(!scheduler.busy());
        QCOMPARE(scheduler.count(State::Canceled), 1);
        QCOMPARE(log().count("qsc:publish"), 1);
        QCOMPARE(log().count("qsc:prepare"), 2);
        QCOMPARE(log().count("qsc:verify"), 1);
        QCOMPARE(log().count("qsc:cleanup"), 2);
        qunsetenv("TEST_SLOW_FILES");
        t.action = Action::Download;
        t.target = "/sdcard/Download/received.txt";
        t.folder = false;
        t.fileStamp = "81a4 6 123 4 27";
        t.directory = local.filePath("received.txt");
        qputenv("TEST_APK", file.fileName().toUtf8());
        scheduler.start({ t }, 1);
        QTRY_VERIFY(!scheduler.busy());
        QCOMPARE(scheduler.count(State::Success), 1);
        QCOMPARE(QFileInfo(t.directory).size(), 6);
        scheduler.start({ t }, 1);
        QTRY_VERIFY(!scheduler.busy());
        QCOMPARE(scheduler.count(State::Failed), 1);
        QCOMPARE(QFileInfo(t.directory).size(), 6);
        t.target = "/sdcard/Download/partial";
        t.directory = local.filePath("partial");
        t.fileStamp = "81a4 10 123 4 27";
        scheduler.start({ t }, 1);
        QTRY_VERIFY(!scheduler.busy());
        QCOMPARE(scheduler.count(State::Failed), 1);
        QVERIFY(!QFileInfo::exists(t.directory));
        QVERIFY(QDir(local.path()).entryList({ ".qsc-*" }, QDir::Hidden | QDir::Dirs).isEmpty());
    }

    void fileManager()
    {
        using namespace batch;
        QTemporaryDir local;
        QVERIFY(local.isValid());
        QFile file(local.filePath("one.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("data");
        file.close();
        Config::getInstance().setBatchUiValue("Page", 7);
        BatchToolDialog dlg;
        dlg.show();
        auto overview = dlg.findChild<QTableWidget *>("overviewTable");
        QTRY_COMPARE(overview->rowCount(), 3);
        overview->item(0, 0)->setCheckState(Qt::Checked);
        overview->item(1, 0)->setCheckState(Qt::Checked);
        auto sections = dlg.findChild<QTabBar *>("sections");
        sections->setCurrentIndex(2);
        auto path = dlg.findChild<QComboBox *>("localPath");
        path->setEditText(local.path());
        path->lineEdit()->returnPressed();
        auto tree = dlg.findChild<QTreeView *>("localFiles");
        auto remote = dlg.findChild<QTableWidget *>("deviceFiles");
        auto combo = dlg.findChild<QComboBox *>("fileDevice");
        auto send = dlg.findChild<QPushButton *>("uploadFile");
        auto distribute = dlg.findChild<QPushButton *>("sendToSelected");
        auto result = dlg.findChild<QTableView *>("results")->model();
        QCOMPARE(combo->count(), 2);
        QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()), 1);
        QTRY_COMPARE(remote->rowCount(), 7);
        tree->selectionModel()->select(tree->model()->index(0, 0, tree->rootIndex()), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        QVERIFY(send->isEnabled() && distribute->isEnabled());
        combo->setCurrentIndex(1);
        combo->activated(1);
        QTRY_COMPARE(remote->rowCount(), 7);
        respond(&dlg, QDialogButtonBox::Yes);
        send->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(result->rowCount(), 1);
        QCOMPARE(result->index(0, 0).data().toString(), QString("beta"));
        QTRY_VERIFY(distribute->isEnabled());
        qputenv("TEST_PUSH_FAIL", "1");
        respond(&dlg, QDialogButtonBox::Yes);
        distribute->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(result->rowCount(), 2);
        QCOMPARE(result->index(0, 3).data().toString(), stateName(State::Success));
        QCOMPARE(result->index(1, 3).data().toString(), stateName(State::Failed));
        qunsetenv("TEST_PUSH_FAIL");
        respond(&dlg, QDialogButtonBox::Yes);
        dlg.findChild<QPushButton *>("retry")->click();
        QTRY_VERIFY(!dlg.isBusy());
        QCOMPARE(result->index(0, 5).data().toInt(), 1);
        QCOMPARE(result->index(1, 5).data().toInt(), 2);
        QCOMPARE(result->index(1, 3).data().toString(), stateName(State::Success));
        QTRY_COMPARE(remote->rowCount(), 7);
        QCOMPARE(combo->currentData().toString(), QString("beta"));
        sections->setCurrentIndex(0);
        QCOMPARE(overview->item(1, 0)->checkState(), Qt::Checked);
        dlg.close();
    }

    void centerNavigation()
    {
        auto &config = Config::getInstance();
        config.setBatchUiValue("Page", 7);
        config.setBatchUiValue("SidebarHidden", false);
        config.setBatchUiValue("ShowResults", false);
        {
            BatchToolDialog dlg;
            dlg.resize(1440, 850);
            dlg.show();
            dlg.activateWindow();
            auto devices = dlg.findChild<QListWidget *>("devices");
            auto overview = dlg.findChild<QTableWidget *>("overviewTable");
            auto search = dlg.findChild<QLineEdit *>("deviceSearch");
            auto sidebar = dlg.findChild<QPushButton *>("deviceToggle");
            auto reset = dlg.findChild<QPushButton *>("resetDeviceFilters");
            auto tabs = dlg.findChild<QTabBar *>("sections");
            auto results = dlg.findChild<QPushButton *>("toggleResults");
            QTRY_COMPARE(overview->rowCount(), 3);
            QVERIFY(!sidebar->isVisible());
            overview->item(0, 0)->setCheckState(Qt::Checked);
            search->setText("no-match");
            QVERIFY(overview->isRowHidden(0));
            QVERIFY(reset->isEnabled());
            reset->click();
            QVERIFY(!overview->isRowHidden(0));
            QVERIFY(!reset->isEnabled());
            QTest::keyClick(&dlg, Qt::Key_3, Qt::ControlModifier);
            QTRY_COMPARE(tabs->currentIndex(), 2);
            QTRY_VERIFY(devices->isVisible());
            auto remote = dlg.findChild<QTableWidget *>("deviceFiles");
            QTRY_COMPARE(remote->rowCount(), 7);
            auto path = dlg.findChild<QComboBox *>("devicePath");
            remote->setFocus();
            QTest::keyClick(remote, Qt::Key_L, Qt::ControlModifier);
            QTRY_VERIFY(path->lineEdit()->hasSelectedText());
            path->setEditText("/sdcard/Download");
            path->lineEdit()->returnPressed();
            QTRY_COMPARE(remote->rowCount(), 7);
            remote->setFocus();
            QTest::keyClick(remote, Qt::Key_Up, Qt::AltModifier);
            QTRY_COMPARE(path->currentText(), QString("/sdcard"));
            const int w = remote->width();
            QTest::keyClick(&dlg, Qt::Key_B, Qt::ControlModifier);
            QTRY_VERIFY(!devices->isVisible());
            QTRY_VERIFY(remote->width() > w);
            QTest::keyClick(&dlg, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
            QTRY_VERIFY(search->hasFocus());
            QCOMPARE(devices->item(0)->checkState(), Qt::Checked);
            QTest::keyClick(&dlg, Qt::Key_J, Qt::ControlModifier);
            QTRY_VERIFY(results->isChecked());
            dlg.resize(800, 540);
            QTRY_VERIFY(!devices->isVisible());
            sidebar->click();
            QTRY_VERIFY(devices->isVisible() && !remote->isVisible());
            QVERIFY(!dlg.findChild<QTableView *>("results")->isVisible());
            sidebar->click();
            QVERIFY(!devices->isVisible() && remote->isVisible());
            QVERIFY(dlg.findChild<QTableView *>("results")->isVisible());
            results->click();
            dlg.resize(1440, 850);
            QTRY_VERIFY(devices->isVisible());
            // End shortcut injection with unmodified navigation. Qt 5 offscreen
            // keeps the preceding Ctrl modifier until the next key event.
            devices->setCurrentRow(0);
            QTest::keyClick(devices, Qt::Key_Down);
            QCOMPARE(devices->currentRow(), 1);
            QCOMPARE(devices->item(0)->checkState(), Qt::Checked);
            sidebar->click();
            QVERIFY(!devices->isVisible());
            dlg.close();
        }
        QVERIFY(config.getBatchUiValue("SidebarHidden").toBool());
        BatchToolDialog restored;
        restored.resize(1300, 800);
        restored.show();
        QTRY_COMPARE(restored.findChild<QListWidget *>("devices")->count(), 3);
        QVERIFY(!restored.findChild<QListWidget *>("devices")->isVisible());
        restored.findChild<QPushButton *>("deviceToggle")->click();
        QVERIFY(restored.findChild<QListWidget *>("devices")->isVisible());
        restored.close();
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
        Config::getInstance().setBatchUiValue("SidebarHidden", false);
        Config::getInstance().setBatchUiValue("ShowResults", QVariant());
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
        QVERIFY(cancel->isVisibleTo(&dlg) && cancel->isEnabled());
        QVERIFY(dlg.rect().contains(cancel->mapTo(&dlg, cancel->rect().bottomRight())));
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
                QVERIFY(run->isVisibleTo(&dlg) && !cancel->isVisibleTo(&dlg));
                QVERIFY(dlg.rect().contains(run->mapTo(&dlg, run->rect().bottomRight())));
                QCOMPARE(dlg.size(), size);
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
            QCOMPARE(table->selectionModel()->selectedRows().size(), 1);
            dlg.resize(1440, 850);
            QTest::qWait(80);
            QCOMPARE(table->selectionModel()->selectedRows().size(), 1);
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save("apps-wide.png");
            dlg.resize(1120, 735);
            QTest::qWait(60);
            QCOMPARE(table->selectionModel()->selectedRows().size(), 1);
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
        auto *smartInstall = dlg.findChild<QCheckBox *>("smartInstall");
        QVERIFY(smartInstall && !smartInstall->isChecked());
        QCOMPARE(smartInstall->isEnabled(), batch::ApkInfo::supported());
        if (batch::ApkInfo::supported()) {
            dlg.findChild<QPushButton *>("checkVersions")->click();
            QTRY_VERIFY(!dlg.isBusy());
            const auto results = dlg.findChild<QTableView *>("results")->model();
            QCOMPARE(results->rowCount(), 2);
            QVERIFY(results->index(0, 4).data().toString().contains(QStringLiteral("版本相同")));
            QVERIFY(results->index(1, 4).data().toString().contains(QStringLiteral("可升级")));
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save("apk-preview.png");
            QVERIFY(!smartInstall->isChecked());
            smartInstall->click();
            QVERIFY(smartInstall->isChecked());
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
        if (resultsToggle->isChecked())
            resultsToggle->click();
        dlg.findChild<QTabBar *>("sections")->setCurrentIndex(3);
        auto scope = dlg.findChild<QComboBox *>("auditScope");
        scope->setCurrentIndex(1);
        QTest::qWait(60);
        if (qEnvironmentVariableIsSet("TEST_SHOTS"))
            dlg.grab().save("audit-ready.png");
        QTimer::singleShot(0, &dlg, [&dlg]() {
            auto panel = dlg.findChild<QDialog *>("auditOptions");
            QVERIFY(panel);
            QTimer::singleShot(5000, panel, &QDialog::reject);
            auto app = panel->findChild<QCheckBox *>("auditAppCheck");
            app->setChecked(true);
            panel->findChild<QLineEdit *>("auditPackage")->setText("com.example.helper");
            panel->findChild<QLineEdit *>("auditVersion")->setText("110");
            panel->findChild<QLineEdit *>("auditNtp")->setText("ntp.aliyun.com");
            QTest::qWait(90);
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                panel->grab().save("audit-rules.png");
            panel->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        dlg.findChild<QPushButton *>("auditConfigure")->click();
        run->click();
        QTRY_VERIFY(!dlg.isBusy());
        auto audits = dlg.findChild<QTableWidget *>("auditTable");
        QCOMPARE(audits->rowCount(), 3);
        QCOMPARE(audits->item(0, 1)->text(), QStringLiteral("正常"));
        QCOMPARE(audits->item(1, 1)->text(), QStringLiteral("警告"));
        QCOMPARE(audits->item(2, 1)->text(), QStringLiteral("异常"));
        audits->selectRow(1);
        for (auto size : { QSize(1080, 710), QSize(800, 540), QSize(911, 475) }) {
            dlg.resize(size);
            QTest::qWait(80);
            QVERIFY(dlg.rect().contains(run->mapTo(&dlg, run->rect().bottomRight())));
            QVERIFY(dlg.rect().contains(scope->mapTo(&dlg, scope->rect().topLeft())));
            QVERIFY(dlg.width() <= size.width() && dlg.height() <= size.height());
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save(QString("audit-%1.png").arg(size.width()));
        }
        tabs->setCurrentIndex(7);
        dlg.findChild<QPushButton *>("toggleResults")->setChecked(false);
        dlg.resize(1100, 675);
        auto overview = dlg.findChild<QTableWidget *>("overviewTable");
        QTRY_COMPARE(overview->rowCount(), 3);
        overview->item(0, 0)->setCheckState(Qt::Checked);
        overview->item(1, 0)->setCheckState(Qt::Checked);
        QTest::qWait(200);
        if (qEnvironmentVariableIsSet("TEST_SHOTS"))
            dlg.grab().save("center.png");
        for (auto size : { QSize(1440, 850), QSize(800, 540) }) {
            dlg.resize(size);
            QTest::qWait(80);
            QCOMPARE(dlg.size(), size);
            QCOMPARE(overview->horizontalScrollBar()->maximum(), 0);
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save(QString("overview-%1.png").arg(size.width()));
        }
        dlg.findChild<QTabBar *>("sections")->setCurrentIndex(2);
        QCOMPARE(tabs->currentIndex(), 6);
        auto path = dlg.findChild<QComboBox *>("localPath");
        auto tree = dlg.findChild<QTreeView *>("localFiles");
        auto remote = dlg.findChild<QTableWidget *>("deviceFiles");
        QDir view(dir.filePath("资料"));
        QVERIFY(QDir().mkpath(view.filePath("配置文件")));
        QVERIFY(QDir().mkpath(view.filePath("离线资源")));
        QFile sample(view.filePath("说明.txt"));
        QVERIFY(sample.open(QIODevice::WriteOnly));
        sample.write("Example");
        sample.close();
        path->setEditText(view.absolutePath());
        path->lineEdit()->returnPressed();
        QTRY_COMPARE(tree->model()->rowCount(tree->rootIndex()), 3);
        QTRY_COMPARE(remote->rowCount(), 7);
        tree->selectionModel()->select(tree->model()->index(0, 0, tree->rootIndex()), QItemSelectionModel::Select | QItemSelectionModel::Rows);
        remote->selectRow(6);
        QVERIFY(dlg.findChild<QPushButton *>("sendToSelected")->isEnabled());
        QVERIFY(dlg.findChild<QPushButton *>("downloadFile")->isEnabled());
        for (auto size : { QSize(1440, 850), QSize(1280, 750), QSize(1000, 660), QSize(800, 540) }) {
            dlg.resize(size);
            QTest::qWait(100);
            QVERIFY(tree->isVisible() && remote->isVisible());
            QCOMPARE(dlg.size(), size);
            QCOMPARE(tree->horizontalScrollBar()->maximum(), 0);
            QCOMPARE(remote->horizontalScrollBar()->maximum(), 0);
            for (const auto &name : { "sendToSelected", "uploadFile", "downloadFile", "deviceToggle" }) {
                auto button = dlg.findChild<QPushButton *>(name);
                QVERIFY(button && button->isVisible());
                QVERIFY(dlg.rect().contains(button->mapTo(&dlg, button->rect().bottomRight())));
            }
            if (qEnvironmentVariableIsSet("TEST_SHOTS"))
                dlg.grab().save(QString("files-%1.png").arg(size.width()));
        }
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
