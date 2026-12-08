// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include <sys/socket.h>
#include <unistd.h>

#include <QCoreApplication>
#include <QSignalSpy>

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

#include "app/dialog_session.h"
#include "app/packet_channel.h"
#include "nightcap/desktop/dialog.h"

namespace nightcap::ui {
namespace {

Arguments Channel(Mode mode) { return {mode, std::nullopt}; }

TEST(DialogStateTest, OneShotTextShowsAtOnceAndIgnoresPackets) {
    DialogState state({Mode::kFailure, "Already running."});
    EXPECT_EQ(state.Start(), DialogEffect::kShow);
    EXPECT_EQ(state.OnPacket('M', "other"), DialogEffect::kNone);
    EXPECT_EQ(state.OnClosed(), DialogEffect::kNone);
    EXPECT_EQ(state.message(), "Already running.");
}

TEST(DialogStateTest, MonitorShowsOnFailureOrLostParentAndQuitsOnSuccess) {
    DialogState failed(Channel(Mode::kMonitor));
    EXPECT_EQ(failed.Start(), DialogEffect::kNone);
    EXPECT_EQ(failed.OnPacket('M', "It broke."), DialogEffect::kNone);
    EXPECT_EQ(failed.OnPacket('L', "/var/log/nightcap"), DialogEffect::kNone);
    EXPECT_EQ(failed.OnPacket('P', "ignored"), DialogEffect::kNone);
    EXPECT_EQ(failed.OnPacket('F', ""), DialogEffect::kShow);
    EXPECT_EQ(failed.OnPacket('M', "late"), DialogEffect::kNone);
    EXPECT_EQ(failed.OnClosed(), DialogEffect::kNone);
    EXPECT_EQ(failed.message(), "It broke.");
    EXPECT_EQ(failed.log_folder(), "/var/log/nightcap");

    DialogState lost(Channel(Mode::kMonitor));
    EXPECT_EQ(lost.OnClosed(), DialogEffect::kShow);

    DialogState fine(Channel(Mode::kFailure));
    EXPECT_EQ(fine.OnPacket('S', ""), DialogEffect::kQuit);
    EXPECT_EQ(fine.OnClosed(), DialogEffect::kNone) << "the parent closes the channel right after success";

    DialogState done(Channel(Mode::kMonitor));
    EXPECT_EQ(done.OnPacket('S', ""), DialogEffect::kQuit);
    EXPECT_EQ(done.OnPacket('F', ""), DialogEffect::kNone);
    EXPECT_EQ(done.OnClosed(), DialogEffect::kNone);
}

TEST(DialogStateTest, ProgressOpensOnTheFirstTextAndTracksPercent) {
    DialogState state(Channel(Mode::kProgress));
    EXPECT_EQ(state.OnPacket('M', "ignored"), DialogEffect::kNone);
    EXPECT_EQ(state.OnPacket('%', "12"), DialogEffect::kNone);
    EXPECT_EQ(state.OnPacket('P', "Downloading"), DialogEffect::kShow);
    EXPECT_EQ(state.percent(), -1);
    EXPECT_EQ(state.OnPacket('%', "12"), DialogEffect::kUpdate);
    EXPECT_EQ(state.percent(), 12);
    EXPECT_EQ(state.OnPacket('P', "Unpacking"), DialogEffect::kUpdate);
    EXPECT_EQ(state.percent(), -1) << "a new step starts without a known percentage";
    EXPECT_EQ(state.OnPacket('%', "47"), DialogEffect::kUpdate);
    EXPECT_EQ(state.percent(), 47);
    EXPECT_EQ(state.OnPacket('%', "many"), DialogEffect::kUpdate);
    EXPECT_EQ(state.percent(), -1);
    EXPECT_EQ(state.OnPacket('%', "101"), DialogEffect::kUpdate);
    EXPECT_EQ(state.percent(), -1);
    EXPECT_EQ(state.OnPacket('F', ""), DialogEffect::kQuit);
    EXPECT_EQ(DialogState(Channel(Mode::kProgress)).OnClosed(), DialogEffect::kQuit);
    EXPECT_EQ(DialogState(Channel(Mode::kProgress)).OnPacket('S', ""), DialogEffect::kQuit);
}

TEST(DialogStateTest, AlertsCollectTheirTextAndButtonsThenShow) {
    DialogState state(Channel(Mode::kAlert));
    EXPECT_EQ(state.Start(), DialogEffect::kNone);
    EXPECT_EQ(state.OnPacket('H', "Roblox"), DialogEffect::kNone);
    EXPECT_EQ(state.OnPacket('M', "Leave Roblox?"), DialogEffect::kNone);
    EXPECT_EQ(state.OnPacket('B', "Continue"), DialogEffect::kNone);
    EXPECT_EQ(state.OnPacket('B', "Cancel"), DialogEffect::kNone);
    EXPECT_EQ(state.OnPacket('F', ""), DialogEffect::kShow);
    EXPECT_EQ(state.OnPacket('B', "late"), DialogEffect::kNone);
    EXPECT_EQ(state.heading(), "Roblox");
    EXPECT_EQ(state.message(), "Leave Roblox?");
    EXPECT_EQ(state.buttons(), (std::vector<std::string>{"Continue", "Cancel"}));
    EXPECT_EQ(state.OnClosed(), DialogEffect::kQuit) << "an open alert goes when the game does";

    DialogState crowded(Channel(Mode::kAlert));
    for (int i = 0; i < 12; ++i) crowded.OnPacket('B', std::to_string(i));
    EXPECT_EQ(crowded.buttons().size(), desktop::kAlertMostButtons);

    EXPECT_EQ(DialogState(Channel(Mode::kAlert)).OnClosed(), DialogEffect::kQuit)
        << "no alert for a parent that is gone";
}

TEST(DialogSessionTest, AnAlertExitsWithTheButtonPickedAndClosingPicksCancel) {
    const auto pick = [](std::vector<const char*> buttons, std::optional<int> clicked) {
        DialogSession session(Channel(Mode::kAlert));
        for (const char* button : buttons) session.OnPacket('B', button);
        session.OnPacket('F', "");
        QSignalSpy finished(&session, &DialogSession::finished);
        if (clicked) {
            session.choose(*clicked);
        } else {
            session.close();
        }
        if (finished.count() != 1) return -1;
        session.choose(0);
        session.close();
        return finished.count() == 1 ? finished.at(0).at(0).toInt() : -2;
    };
    EXPECT_EQ(pick({"Retry", "Cancel"}, 0), desktop::kAlertExitFirstButton);
    EXPECT_EQ(pick({"Retry", "Cancel"}, 1), desktop::kAlertExitFirstButton + 1);
    EXPECT_EQ(pick({"Retry", "Cancel"}, std::nullopt), desktop::kAlertExitFirstButton + 1);
    EXPECT_EQ(pick({"Cancel", "Retry", "Help"}, std::nullopt), desktop::kAlertExitFirstButton);
    EXPECT_EQ(pick({"Retry", "Help", "cancel"}, std::nullopt), desktop::kAlertExitFirstButton + 2);
    EXPECT_EQ(pick({"Retry", "Quit"}, std::nullopt), desktop::kAlertExitFirstButton) << "no Cancel: the default";
    EXPECT_EQ(pick({"OK"}, std::nullopt), desktop::kAlertExitFirstButton);
    EXPECT_EQ(pick({"OK"}, 5), -1) << "a button that is not there picks nothing";

    DialogSession session(Channel(Mode::kAlert));
    session.OnPacket('H', "Roblox");
    session.OnPacket('M', "Authentication failed.\n\nError Code: 403");
    session.OnPacket('F', "");
    EXPECT_EQ(session.heading(), "Roblox");
    EXPECT_EQ(session.body(), "Authentication failed.\n\nError Code: 403");
    EXPECT_EQ(session.buttons(), QStringList{QStringLiteral("OK")}) << "an alert with no buttons has OK";
}

TEST(DialogSessionTest, SplitsTheMessageAndFallsBackOnBadText) {
    DialogSession failure({Mode::kFailure, "Nightcap could not apply your FFlags.\n\nfflags.json: line 3"});
    EXPECT_EQ(failure.heading(), "Nightcap");
    EXPECT_EQ(failure.body(), "Nightcap could not apply your FFlags.");
    EXPECT_EQ(failure.details(), "fflags.json: line 3");
    EXPECT_FALSE(failure.hasLogFolder());

    DialogSession empty({Mode::kFailure, ""});
    EXPECT_EQ(empty.body(), "Nightcap closed unexpectedly because of an internal error.");
    DialogSession broken({Mode::kFailure, "\xff\xfe"});
    EXPECT_EQ(broken.body(), "Nightcap closed unexpectedly because of an internal error.");

    DialogSession warning({Mode::kWarning, "Your session ended."});
    EXPECT_EQ(warning.heading(), "You were signed out");
    EXPECT_EQ(warning.body(), "Your session ended.");
    DialogSession titled({Mode::kWarning, "Keyring locked\n\nUnlock it to stay signed in."});
    EXPECT_EQ(titled.heading(), "Keyring locked");
    EXPECT_EQ(titled.body(), "Unlock it to stay signed in.");
    EXPECT_EQ(DialogSession({Mode::kProgress, std::nullopt}).body(), "Installing Roblox...");
}

TEST(DialogSessionTest, ClosingKeepsCopiedDetailsUntilAnotherAppTakesTheClipboard) {
    DialogSession session({Mode::kFailure, "It broke.\n\ntrace"});
    bool owned = true;
    session.desktop().set_clipboard_owner([&owned] { return owned; });
    QSignalSpy hidden(&session, &DialogSession::hide);
    QSignalSpy finished(&session, &DialogSession::finished);

    session.copyDetails();
    session.close();
    EXPECT_EQ(hidden.count(), 1);
    EXPECT_EQ(finished.count(), 0) << "quitting now would empty the clipboard";
    session.close();
    emit session.desktop().clipboardChanged();
    EXPECT_EQ(finished.count(), 0) << "a change that leaves us the owner is our own";
    owned = false;
    emit session.desktop().clipboardChanged();
    EXPECT_EQ(finished.count(), 1);
    emit session.desktop().clipboardChanged();
    EXPECT_EQ(finished.count(), 1);

    DialogSession uncopied({Mode::kFailure, "It broke."});
    uncopied.desktop().set_clipboard_owner([] { return true; });
    QSignalSpy quit(&uncopied, &DialogSession::finished);
    uncopied.close();
    EXPECT_EQ(quit.count(), 1);
}

class DialogChannelTest : public ::testing::Test {
protected:
    void SetUp() override { ASSERT_EQ(::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, ends_), 0); }
    void TearDown() override {
        for (int end : ends_) {
            if (end >= 0) ::close(end);
        }
    }
    void Send(char kind, std::string_view payload) {
        std::string packet(1, kind);
        packet += payload;
        ASSERT_EQ(::send(ends_[0], packet.data(), packet.size(), MSG_NOSIGNAL), static_cast<ssize_t>(packet.size()));
    }
    void CloseSender() { ::close(std::exchange(ends_[0], -1)); }

    int ends_[2] = {-1, -1};
};

TEST_F(DialogChannelTest, FailurePacketsReachTheSessionInOrder) {
    DialogSession session({Mode::kFailure, std::nullopt});
    PacketChannel channel(ends_[1]);
    QObject::connect(&channel, &PacketChannel::packet, &session, &DialogSession::OnPacket);
    QObject::connect(&channel, &PacketChannel::closed, &session, &DialogSession::OnClosed);
    QSignalSpy shown(&session, &DialogSession::show);
    QSignalSpy finished(&session, &DialogSession::finished);
    session.Start();

    Send(desktop::kPacketMessage, "Roblox could not update.\n\nconnection reset");
    Send(desktop::kPacketLogFolder, "/tmp");
    Send(desktop::kPacketFailure, "");
    CloseSender();
    ASSERT_TRUE(shown.wait(5000));
    QCoreApplication::processEvents();
    EXPECT_EQ(shown.count(), 1);
    EXPECT_EQ(finished.count(), 0);
    EXPECT_EQ(session.body(), "Roblox could not update.");
    EXPECT_EQ(session.details(), "connection reset");
    EXPECT_TRUE(session.hasLogFolder());
    EXPECT_FALSE(channel.open());

    bool opened = false;
    session.desktop().set_opener([&opened](const QUrl& url) {
        opened = url.toLocalFile() == "/tmp";
        return true;
    });
    session.openLogFolder();
    EXPECT_TRUE(opened);
    session.close();
    EXPECT_EQ(finished.count(), 1);
    EXPECT_EQ(finished.front().front().toInt(), kExitOk);
}

TEST_F(DialogChannelTest, ProgressFollowsPacketsAndQuitsWhenTheParentGoes) {
    DialogSession session({Mode::kProgress, std::nullopt});
    PacketChannel channel(ends_[1]);
    QObject::connect(&channel, &PacketChannel::packet, &session, &DialogSession::OnPacket);
    QObject::connect(&channel, &PacketChannel::closed, &session, &DialogSession::OnClosed);
    QSignalSpy shown(&session, &DialogSession::show);
    QSignalSpy changed(&session, &DialogSession::changed);
    QSignalSpy finished(&session, &DialogSession::finished);

    Send(desktop::kPacketProgress, "Downloading version 0.748");
    ASSERT_TRUE(shown.wait(5000));
    EXPECT_EQ(session.body(), "Downloading version 0.748");
    EXPECT_EQ(session.percent(), -1);
    Send(desktop::kPacketPercent, "47");
    ASSERT_TRUE(changed.wait(5000));
    EXPECT_EQ(session.percent(), 47);
    CloseSender();
    ASSERT_TRUE(finished.wait(5000));
    EXPECT_EQ(shown.count(), 1);
}

TEST_F(DialogChannelTest, ADescriptorThatIsNoSocketCountsAsClosed) {
    int pipe_ends[2] = {-1, -1};
    ASSERT_EQ(::pipe(pipe_ends), 0);
    ::close(pipe_ends[1]);
    PacketChannel channel(pipe_ends[0]);
    QSignalSpy closed(&channel, &PacketChannel::closed);
    ASSERT_TRUE(closed.wait(5000));
    ::close(pipe_ends[0]);
}

}
}
