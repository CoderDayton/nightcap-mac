// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "bridge/host_opener.h"

#include <QDBusConnection>
#include <QDesktopServices>
#include <QProcess>
#include <QStandardPaths>
#include <QTest>
#include <QUrl>

#include <gtest/gtest.h>

#include <filesystem>

#include "support/scratch.h"

namespace nightcap::ui {

// Stands where Qt would hand the folder to the portal.
class QtOpener : public QObject {
    Q_OBJECT

public:
    QtOpener() { QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "open"); }
    ~QtOpener() override { QDesktopServices::unsetUrlHandler(QStringLiteral("file")); }

    QList<QUrl> opened;

public slots:
    void open(const QUrl& url) { opened.append(url); }
};

namespace {

namespace fs = std::filesystem;

constexpr auto kConnection = "host-opener-test";

class HostOpenerTest : public ::testing::Test {
protected:
    void SetUp() override {
        const QString daemon = QStandardPaths::findExecutable(QStringLiteral("dbus-daemon"));
        if (daemon.isEmpty()) GTEST_SKIP() << "no dbus-daemon";
        bus_.start(daemon,
                   {QStringLiteral("--session"), QStringLiteral("--nofork"), QStringLiteral("--print-address")});
        ASSERT_TRUE(bus_.waitForReadyRead(10000));
        address_ = QString::fromUtf8(bus_.readLine()).trimmed();
        ASSERT_TRUE(QDBusConnection::connectToBus(address_, QString::fromLatin1(kConnection)).isConnected());

        const fs::path stub = scratch_.path() / "xdg-open";
        test_support::WriteFile(stub, "#!/bin/sh\nprintf %s \"$1\" > '" + opened_file().string() + "'\n");
        fs::permissions(stub, fs::perms::owner_all);
        qputenv("PATH", QByteArray::fromStdString(scratch_.path().string()) + ':' + path_);
    }

    void TearDown() override {
        qputenv("PATH", path_);
        QDBusConnection::disconnectFromBus(QString::fromLatin1(kConnection));
        for (QProcess* process : {&portal_, &bus_}) {
            process->kill();
            process->waitForFinished();
        }
    }

    void StartPortal(const QString& display) {
        QProcessEnvironment environment;
        environment.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), address_);
        environment.insert(QStringLiteral("WAYLAND_DISPLAY"), display);
        portal_.setProcessEnvironment(environment);
        portal_.start(QStringLiteral(NIGHTCAP_PORTAL_STAND_IN), QStringList());
        ASSERT_TRUE(portal_.waitForReadyRead(10000));
    }

    fs::path opened_file() const { return scratch_.path() / "opened"; }
    static QDBusConnection bus() { return QDBusConnection(QString::fromLatin1(kConnection)); }

    const QUrl folder_ = QUrl::fromLocalFile(QStringLiteral("/tmp/a folder"));
    QtOpener qt_;

private:
    test_support::ScratchDir scratch_;
    const QByteArray path_ = qgetenv("PATH");
    QProcess bus_;
    QProcess portal_;
    QString address_;
};

TEST_F(HostOpenerTest, APortalWithoutADisplayIsPassedOver) {
    StartPortal(QString());
    EXPECT_TRUE(OpenInDefaultProgram(folder_, bus()));
    EXPECT_TRUE(QTest::qWaitFor([&] { return test_support::ReadFile(opened_file()) == "file:///tmp/a%20folder"; }));
    EXPECT_TRUE(qt_.opened.isEmpty()) << "the portal would start a file manager that ends at once";
}

TEST_F(HostOpenerTest, APortalWithADisplayIsUsedAsBefore) {
    StartPortal(QStringLiteral("wayland-0"));
    EXPECT_TRUE(OpenInDefaultProgram(folder_, bus()));
    EXPECT_EQ(qt_.opened, QList<QUrl>{folder_});
    EXPECT_FALSE(fs::exists(opened_file()));
}

TEST_F(HostOpenerTest, WithoutARunningPortalQtDecides) {
    EXPECT_TRUE(OpenInDefaultProgram(folder_, bus()));
    EXPECT_EQ(qt_.opened, QList<QUrl>{folder_});
    EXPECT_FALSE(fs::exists(opened_file()));
}

}
}

#include "host_opener_test.moc"
