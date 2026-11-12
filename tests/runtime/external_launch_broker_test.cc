// Copyright 2026 CoderDayton
// SPDX-License-Identifier: Apache-2.0

#include "nightcap/runtime/external_launch_broker.h"

#include <gtest/gtest.h>
#include <stddef.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "nightcap/runtime/single_instance_lock.h"

namespace nightcap::runtime {
namespace {

std::string Link(int place_id, const std::string& game_instance_id = {}) {
  std::string link = "roblox-player:1+launchmode:play+gameinfo:ticket+placelauncherurl:https%3A%2F%2Fwww.roblox.com%2FGame%2FPlaceLauncher.ashx%3FplaceId%3D" +
                     std::to_string(place_id);
  if (!game_instance_id.empty()) link += "%26gameId%3D" + game_instance_id;
  return link;
}

struct CaptureProbe {
  std::vector<std::string> links;
  bool reject_next = false;
};

Status Capture(void* context, const std::string& link) {
  auto* probe = static_cast<CaptureProbe*>(context);
  if (probe == nullptr) return Status::Error(StatusCode::kInvalidArgument, "capture probe is null");
  if (probe->reject_next) {
    probe->reject_next = false;
    return Status::Error(StatusCode::kUnavailable, "capture sink is temporarily full");
  }
  probe->links.push_back(link);
  return Status::Ok();
}

sockaddr_un Address(const std::filesystem::path& path, socklen_t* length) {
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  const std::string encoded = path.string();
  std::memcpy(address.sun_path, encoded.c_str(), encoded.size() + 1);
  *length = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + encoded.size() + 1);
  return address;
}

TEST(RobloxLaunchLink, AcceptsBothProtocolsInAnyCase) {
  EXPECT_TRUE(IsRobloxLaunchLink(Link(1)));
  EXPECT_TRUE(IsRobloxLaunchLink("roblox://navigation/home"));
  EXPECT_TRUE(IsRobloxLaunchLink("ROBLOX-PLAYER:1+launchmode:app"));
  EXPECT_TRUE(IsRobloxLaunchLink("Roblox:experiences/start?placeId=1"));
}

TEST(RobloxLaunchLink, RejectsOtherSchemesAndUnsafeText) {
  EXPECT_FALSE(IsRobloxLaunchLink(""));
  EXPECT_FALSE(IsRobloxLaunchLink("roblox"));
  EXPECT_FALSE(IsRobloxLaunchLink("https://www.roblox.com/games/1"));
  EXPECT_FALSE(IsRobloxLaunchLink("roblox-studio:1+launchmode:edit"));
  EXPECT_FALSE(IsRobloxLaunchLink("robloxx:1"));
  EXPECT_FALSE(IsRobloxLaunchLink("roblox-player:1\n+launchmode:play"));
  EXPECT_FALSE(IsRobloxLaunchLink(std::string("roblox:a\0b", 10)));
  EXPECT_FALSE(IsRobloxLaunchLink("roblox:\x7f"));
  EXPECT_FALSE(IsRobloxLaunchLink("roblox:" + std::string(kMaximumLaunchLinkBytes, 'a')));
}

TEST(RobloxLaunchLink, RedactsLinksAndTheirTicketInLogLines) {
  EXPECT_EQ(RedactRobloxLaunchLinks("(AppDelegate) application:openURLs:" + Link(1)),
            "(AppDelegate) application:openURLs:roblox-player:[redacted]");
  EXPECT_EQ(RedactRobloxLaunchLinks("protocol url \"ROBLOX-PLAYER:1+gameinfo:abc\" done\n"),
            "protocol url \"ROBLOX-PLAYER:[redacted]\" done\n");
  EXPECT_EQ(RedactRobloxLaunchLinks("deeplink roblox://experiences/start?accessCode=x, then"),
            "deeplink roblox:[redacted] then");
  EXPECT_EQ(RedactRobloxLaunchLinks("(AppDelegate) Argument 2 = gameinfo:SECRET-ticket"),
            "(AppDelegate) Argument 2 = gameinfo:[redacted]");
}

TEST(RobloxLaunchLink, LeavesOtherTextAlone) {
  for (const std::string text : {"Welcome to Roblox: have fun", "https://www.roblox.com/games/1",
                                 "notroblox:thing", "(AppDelegate) Argument 1 = launchmode:app", ""}) {
    EXPECT_EQ(RedactRobloxLaunchLinks(text), text);
  }
}

class ExternalLaunchBrokerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    char pattern[] = "/tmp/nightcap-external-launch-test-XXXXXX";
    char* created = mkdtemp(pattern);
    ASSERT_NE(created, nullptr);
    directory_ = created;
    ASSERT_EQ(chmod(directory_.c_str(), 0700), 0);
    options_.socket_path = directory_ / "broker.sock";
    options_.forwarding_timeout_ms = 1000;
  }

  void TearDown() override {
    if (broker_ != nullptr) {
      ClearActiveExternalLaunchBroker(broker_.get());
      EXPECT_TRUE(broker_->Shutdown().ok());
      broker_.reset();
    }
    std::error_code ignored;
    std::filesystem::remove_all(directory_, ignored);
  }

  void Start(std::size_t maximum_pending_launches = kMaximumPendingExternalLaunches) {
    options_.maximum_pending_launches = maximum_pending_launches;
    const Status status = ExternalLaunchBroker::StartOwnerAfterLockAcquired(options_, &broker_);
    ASSERT_TRUE(status.ok()) << status.message();
  }

  std::filesystem::path directory_;
  ExternalLaunchBrokerOptions options_;
  std::shared_ptr<ExternalLaunchBroker> broker_;
};

TEST_F(ExternalLaunchBrokerTest, QueuesAndDrainsInitialRequestsInFifoOrder) {
  Start();
  ASSERT_TRUE(broker_->QueueInitialRequest(Link(1001)).ok());
  ASSERT_TRUE(broker_->QueueInitialRequest(Link(1002, "server-two")).ok());

  CaptureProbe probe;
  const Status status = broker_->Drain({&probe, Capture}, kMaximumPendingExternalLaunches);
  ASSERT_TRUE(status.ok()) << status.message();
  ASSERT_EQ(probe.links.size(), 2u);
  EXPECT_EQ(probe.links[0], Link(1001));
  EXPECT_EQ(probe.links[1], Link(1002, "server-two"));
  EXPECT_EQ(broker_->pending_launch_count(), 0u);
}

TEST_F(ExternalLaunchBrokerTest, RejectsALinkThatIsNotRoblox) {
  Start();
  const Status status = broker_->QueueInitialRequest("https://example.com/");
  EXPECT_FALSE(status.ok());
  EXPECT_EQ(status.code(), StatusCode::kInvalidArgument);
  EXPECT_EQ(broker_->pending_launch_count(), 0u);
  EXPECT_EQ(ExternalLaunchBroker::ForwardToOwner(options_, "file:///etc/passwd").code(),
            StatusCode::kInvalidArgument);
}

TEST_F(ExternalLaunchBrokerTest, QueuesControlledStartBeforeListenerAccepts) {
  const std::string initial = Link(1501, "first-click");
  const Status start_status = ExternalLaunchBroker::StartOwnerAfterLockAcquired(options_, &broker_, &initial);
  ASSERT_TRUE(start_status.ok()) << start_status.message();
  ASSERT_TRUE(ExternalLaunchBroker::ForwardToOwner(options_, Link(1502, "second-click")).ok());

  CaptureProbe probe;
  ASSERT_TRUE(broker_->Drain({&probe, Capture}, 2).ok());
  ASSERT_EQ(probe.links.size(), 2u);
  EXPECT_EQ(probe.links[0], Link(1501, "first-click"));
  EXPECT_EQ(probe.links[1], Link(1502, "second-click"));
}

TEST_F(ExternalLaunchBrokerTest, IgnoresProcessLocalXdgRuntimeDirectory) {
  const char* previous = std::getenv("XDG_RUNTIME_DIR");
  const bool had_previous = previous != nullptr;
  const std::string previous_value = had_previous ? previous : "";
  ASSERT_EQ(setenv("XDG_RUNTIME_DIR", directory_.c_str(), 1), 0);

  std::filesystem::path resolved;
  const Status status = ResolveExternalLaunchSocketPath(true, &resolved);

  if (had_previous) {
    EXPECT_EQ(setenv("XDG_RUNTIME_DIR", previous_value.c_str(), 1), 0);
  } else {
    EXPECT_EQ(unsetenv("XDG_RUNTIME_DIR"), 0);
  }
  ASSERT_TRUE(status.ok()) << status.message();
  EXPECT_NE(resolved.parent_path(), directory_);
  EXPECT_NE(resolved.filename().string().find(CurrentExecutableInstanceKey()), std::string::npos);
}

TEST_F(ExternalLaunchBrokerTest, ForwardsTheLinkAndWaitsForOwnerAck) {
  Start();
  const Status status = ExternalLaunchBroker::ForwardToOwner(options_, Link(2001, "private-instance"));
  ASSERT_TRUE(status.ok()) << status.message();
  ASSERT_EQ(broker_->pending_launch_count(), 1u);

  CaptureProbe probe;
  ASSERT_TRUE(broker_->Drain({&probe, Capture}, 1).ok());
  ASSERT_EQ(probe.links.size(), 1u);
  EXPECT_EQ(probe.links[0], Link(2001, "private-instance"));
}

TEST_F(ExternalLaunchBrokerTest, ForwardsTheLongestAllowedLink) {
  Start();
  std::string link = "roblox:";
  link.resize(kMaximumLaunchLinkBytes, 'a');
  ASSERT_TRUE(ExternalLaunchBroker::ForwardToOwner(options_, link).ok());

  CaptureProbe probe;
  ASSERT_TRUE(broker_->Drain({&probe, Capture}, 1).ok());
  ASSERT_EQ(probe.links.size(), 1u);
  EXPECT_EQ(probe.links[0], link);
}

TEST_F(ExternalLaunchBrokerTest, RetriesWhileOwnerCompletesControlledStart) {
  EXPECT_EQ(ExternalLaunchBrokerOptions{}.forwarding_timeout_ms, 30000);
  Status forwarded = Status::Error(StatusCode::kUnavailable, "not attempted");
  const std::string link = Link(2501);
  const ExternalLaunchBrokerOptions client_options = options_;
  std::thread client([&forwarded, &link, &client_options]() {
    forwarded = ExternalLaunchBroker::ForwardToOwner(client_options, link);
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(100));

  Start();
  client.join();

  ASSERT_TRUE(forwarded.ok()) << forwarded.message();
  EXPECT_EQ(broker_->pending_launch_count(), 1u);
}

TEST_F(ExternalLaunchBrokerTest, FailsClosedWhenOwnerQueueIsFull) {
  Start(1);
  ASSERT_TRUE(broker_->QueueInitialRequest(Link(3001)).ok());

  const Status local_status = broker_->QueueInitialRequest(Link(3002));
  EXPECT_FALSE(local_status.ok());
  EXPECT_EQ(local_status.code(), StatusCode::kUnavailable);

  const Status forwarded_status = ExternalLaunchBroker::ForwardToOwner(options_, Link(3003));
  EXPECT_FALSE(forwarded_status.ok());
  EXPECT_EQ(forwarded_status.code(), StatusCode::kUnavailable);
  EXPECT_EQ(broker_->pending_launch_count(), 1u);
}

TEST_F(ExternalLaunchBrokerTest, RequeuesAtFrontWhenDownstreamIsBusy) {
  Start();
  ASSERT_TRUE(broker_->QueueInitialRequest(Link(4001)).ok());
  ASSERT_TRUE(broker_->QueueInitialRequest(Link(4002)).ok());

  CaptureProbe probe;
  probe.reject_next = true;
  const Status first = broker_->Drain({&probe, Capture}, 2);
  EXPECT_FALSE(first.ok());
  EXPECT_EQ(first.code(), StatusCode::kUnavailable);
  EXPECT_EQ(broker_->pending_launch_count(), 2u);

  ASSERT_TRUE(broker_->Drain({&probe, Capture}, 2).ok());
  ASSERT_EQ(probe.links.size(), 2u);
  EXPECT_EQ(probe.links[0], Link(4001));
  EXPECT_EQ(probe.links[1], Link(4002));
}

TEST_F(ExternalLaunchBrokerTest, RejectsMalformedWirePacketWithoutQueueing) {
  Start();
  for (const std::string& packet :
       {std::string("wrong"), std::string("NIGHTCAP-EXTERNAL-LAUNCH/1\nhttps://example.com/")}) {
    const int peer = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    ASSERT_GE(peer, 0);
    socklen_t length = 0;
    const sockaddr_un address = Address(options_.socket_path, &length);
    ASSERT_EQ(connect(peer, reinterpret_cast<const sockaddr*>(&address), length), 0);
    ASSERT_EQ(send(peer, packet.data(), packet.size(), MSG_NOSIGNAL), static_cast<ssize_t>(packet.size()));
    std::array<unsigned char, 5> reply{};
    ASSERT_EQ(recv(peer, reply.data(), reply.size(), 0), static_cast<ssize_t>(reply.size()));
    close(peer);

    EXPECT_EQ(reply[0], 'N');
    EXPECT_EQ(reply[1], 'C');
    EXPECT_EQ(reply[2], 'L');
    EXPECT_EQ(reply[3], '1');
    EXPECT_EQ(reply[4], 1);
  }
  EXPECT_EQ(broker_->pending_launch_count(), 0u);
}

TEST_F(ExternalLaunchBrokerTest, ReplacesOnlyAnOwnedStaleSocket) {
  const int stale = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
  ASSERT_GE(stale, 0);
  socklen_t length = 0;
  const sockaddr_un address = Address(options_.socket_path, &length);
  ASSERT_EQ(bind(stale, reinterpret_cast<const sockaddr*>(&address), length), 0);
  close(stale);

  Start();
  EXPECT_TRUE(std::filesystem::is_socket(options_.socket_path));
  ASSERT_TRUE(broker_->Shutdown().ok());
  EXPECT_FALSE(std::filesystem::exists(options_.socket_path));
}

TEST_F(ExternalLaunchBrokerTest, PreservesNonSocketEndpointAndRefusesStart) {
  std::ofstream endpoint(options_.socket_path);
  endpoint << "not a socket";
  endpoint.close();

  const Status status = ExternalLaunchBroker::StartOwnerAfterLockAcquired(options_, &broker_);
  EXPECT_FALSE(status.ok());
  EXPECT_EQ(status.code(), StatusCode::kFailedPrecondition);
  EXPECT_TRUE(std::filesystem::is_regular_file(options_.socket_path));
}

TEST_F(ExternalLaunchBrokerTest, GlobalAttachmentDrainsAndRequiresOneOwner) {
  Start();
  ASSERT_TRUE(InstallActiveExternalLaunchBroker(broker_).ok());
  const Status duplicate = InstallActiveExternalLaunchBroker(broker_);
  EXPECT_FALSE(duplicate.ok());
  EXPECT_EQ(duplicate.code(), StatusCode::kFailedPrecondition);
  ASSERT_TRUE(broker_->QueueInitialRequest(Link(5001)).ok());

  CaptureProbe probe;
  ASSERT_TRUE(DrainActiveExternalLaunchRequests({&probe, Capture}, 1).ok());
  ASSERT_EQ(probe.links.size(), 1u);
  EXPECT_EQ(probe.links[0], Link(5001));

  ClearActiveExternalLaunchBroker(broker_.get());
  EXPECT_EQ(GetActiveExternalLaunchBroker(), nullptr);
}

struct BlockingProbe {
  std::mutex* gate_mutex;
  std::condition_variable* gate;
  bool* released;
  std::atomic<bool>* dispatching;
};

Status BlockUntilReleased(void* context, const std::string&) {
  auto* probe = static_cast<BlockingProbe*>(context);
  probe->dispatching->store(true, std::memory_order_release);
  std::unique_lock<std::mutex> lock(*probe->gate_mutex);
  probe->gate->wait(lock, [probe] { return *probe->released; });
  return Status::Ok();
}

TEST_F(ExternalLaunchBrokerTest, IdleDrainDoesNotWaitForAnInFlightDispatch) {
  Start();
  ASSERT_TRUE(broker_->QueueInitialRequest(Link(7001)).ok());

  std::mutex gate_mutex;
  std::condition_variable gate;
  bool released = false;
  std::atomic<bool> dispatching{false};
  BlockingProbe blocking{&gate_mutex, &gate, &released, &dispatching};
  const ExternalLaunchSink blocking_sink{&blocking, BlockUntilReleased};

  std::thread holder([&] { EXPECT_TRUE(broker_->Drain(blocking_sink, 1).ok()); });
  while (!dispatching.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));

  std::thread releaser([&] {
    std::this_thread::sleep_for(std::chrono::seconds(2));
    {
      std::lock_guard<std::mutex> lock(gate_mutex);
      released = true;
    }
    gate.notify_all();
  });

  CaptureProbe probe;
  const auto started = std::chrono::steady_clock::now();
  const Status idle = broker_->Drain({&probe, Capture}, 4);
  const auto elapsed = std::chrono::steady_clock::now() - started;

  releaser.join();
  holder.join();

  EXPECT_TRUE(idle.ok()) << idle.message();
  EXPECT_TRUE(probe.links.empty());
  EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 250)
      << "idle drain blocked behind the in-flight dispatch";
}

TEST_F(ExternalLaunchBrokerTest, DeliversARequestQueuedDuringADispatch) {
  Start();
  ASSERT_TRUE(broker_->QueueInitialRequest(Link(7101)).ok());

  std::mutex gate_mutex;
  std::condition_variable gate;
  bool released = false;
  std::atomic<bool> dispatching{false};
  BlockingProbe blocking{&gate_mutex, &gate, &released, &dispatching};
  const ExternalLaunchSink blocking_sink{&blocking, BlockUntilReleased};

  std::thread holder([&] { EXPECT_TRUE(broker_->Drain(blocking_sink, 1).ok()); });
  while (!dispatching.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));

  ASSERT_TRUE(broker_->QueueInitialRequest(Link(7102)).ok());
  EXPECT_EQ(broker_->pending_launch_count(), 1u);

  {
    std::lock_guard<std::mutex> lock(gate_mutex);
    released = true;
  }
  gate.notify_all();
  holder.join();

  CaptureProbe probe;
  ASSERT_TRUE(broker_->Drain({&probe, Capture}, 4).ok());
  ASSERT_EQ(probe.links.size(), 1u);
  EXPECT_EQ(probe.links[0], Link(7102));
  EXPECT_EQ(broker_->pending_launch_count(), 0u);
}

}
}
