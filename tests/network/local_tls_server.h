// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

namespace nightcap::test_support {

inline int ListenLocal(int backlog, std::uint16_t* port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) throw std::runtime_error("socket failed");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof address;
    if (::bind(fd, reinterpret_cast<sockaddr*>(&address), length) != 0 || ::listen(fd, backlog) != 0 ||
        ::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length) != 0) {
        ::close(fd);
        throw std::runtime_error("bind failed");
    }
    *port = ntohs(address.sin_port);
    return fd;
}

inline bool WaitReadable(int fd, const std::atomic<bool>& stop) {
    while (!stop) {
        pollfd entry{fd, POLLIN, 0};
        const int ready = ::poll(&entry, 1, 20);
        if (ready > 0) return true;
        if (ready < 0) return false;
    }
    return false;
}

struct Reply {
    int status = 200;
    std::string body;
    bool hang = false;
    // Extra response header lines, each ending in \r\n.
    std::string headers{};
};

class LocalTlsServer {
public:
    using Handler = std::function<Reply(const std::string& path)>;

    LocalTlsServer(const std::filesystem::path& ca_file, Handler handler) : handler_(std::move(handler)) {
        std::signal(SIGPIPE, SIG_IGN);
        MakeCertificate(ca_file);
        listener_ = ListenLocal(16, &port_);
        thread_ = std::thread([this] { Serve(); });
    }
    ~LocalTlsServer() {
        stop_ = true;
        thread_.join();
        ::close(listener_);
        SSL_CTX_free(context_);
    }
    LocalTlsServer(const LocalTlsServer&) = delete;
    LocalTlsServer& operator=(const LocalTlsServer&) = delete;

    std::uint16_t port() const { return port_; }
    std::string Url(const std::string& path) const { return "https://127.0.0.1:" + std::to_string(port_) + path; }
    int connections() const { return connections_; }
    int requests() const { return requests_; }
    std::string last_head() const {
        const std::lock_guard guard(head_lock_);
        return last_head_;
    }
    std::string last_body() const {
        const std::lock_guard guard(head_lock_);
        return last_body_;
    }

private:
    void MakeCertificate(const std::filesystem::path& ca_file) {
        EVP_PKEY* key = EVP_EC_gen("P-256");
        X509* certificate = X509_new();
        ASN1_INTEGER_set(X509_get_serialNumber(certificate), 1);
        X509_gmtime_adj(X509_getm_notBefore(certificate), -3600);
        X509_gmtime_adj(X509_getm_notAfter(certificate), 86400);
        X509_set_pubkey(certificate, key);
        X509_NAME* name = X509_NAME_new();
        X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>("127.0.0.1"), -1,
                                   -1, 0);
        X509_set_subject_name(certificate, name);
        X509_set_issuer_name(certificate, name);
        X509_NAME_free(name);
        X509V3_CTX v3{};
        X509V3_set_ctx(&v3, certificate, certificate, nullptr, nullptr, 0);
        for (const auto& [id, value] :
             {std::pair{NID_subject_alt_name, "IP:127.0.0.1"}, std::pair{NID_basic_constraints, "critical,CA:TRUE"}}) {
            X509_EXTENSION* extension = X509V3_EXT_conf_nid(nullptr, &v3, id, value);
            X509_add_ext(certificate, extension, -1);
            X509_EXTENSION_free(extension);
        }
        X509_sign(certificate, key, EVP_sha256());
        std::FILE* out = std::fopen(ca_file.c_str(), "w");
        if (out == nullptr) throw std::runtime_error("cannot write the test CA");
        PEM_write_X509(out, certificate);
        std::fclose(out);
        context_ = SSL_CTX_new(TLS_server_method());
        SSL_CTX_use_certificate(context_, certificate);
        SSL_CTX_use_PrivateKey(context_, key);
        X509_free(certificate);
        EVP_PKEY_free(key);
    }

    void Serve() {
        while (WaitReadable(listener_, stop_)) {
            const int client = ::accept4(listener_, nullptr, nullptr, SOCK_CLOEXEC);
            if (client < 0) continue;
            ++connections_;
            SSL* ssl = SSL_new(context_);
            SSL_set_fd(ssl, client);
            if (SSL_accept(ssl) == 1) Talk(ssl, client);
            SSL_shutdown(ssl);
            SSL_free(ssl);
            ::close(client);
        }
    }

    void Talk(SSL* ssl, int client) {
        std::string pending;
        for (;;) {
            std::size_t end = pending.find("\r\n\r\n");
            while (end == std::string::npos) {
                if (SSL_pending(ssl) == 0 && !WaitReadable(client, stop_)) return;
                char buffer[4096];
                const int got = SSL_read(ssl, buffer, sizeof buffer);
                if (got <= 0) return;
                pending.append(buffer, static_cast<std::size_t>(got));
                end = pending.find("\r\n\r\n");
            }
            const std::string head = pending.substr(0, end);
            pending.erase(0, end + 4);
            const std::size_t length = ContentLength(head);
            while (pending.size() < length) {
                if (SSL_pending(ssl) == 0 && !WaitReadable(client, stop_)) return;
                char buffer[4096];
                const int got = SSL_read(ssl, buffer, sizeof buffer);
                if (got <= 0) return;
                pending.append(buffer, static_cast<std::size_t>(got));
            }
            {
                const std::lock_guard guard(head_lock_);
                last_head_ = head;
                last_body_ = pending.substr(0, length);
            }
            pending.erase(0, length);
            ++requests_;
            const std::size_t space = head.find(' ');
            const std::string path = head.substr(space + 1, head.find(' ', space + 1) - space - 1);
            const Reply reply = handler_(path);
            if (reply.hang) {
                while (!stop_) std::this_thread::sleep_for(std::chrono::milliseconds(10));
                return;
            }
            const std::string response =
                "HTTP/1.1 " + std::to_string(reply.status) + " X\r\n" + reply.headers +
                "Content-Type: application/json\r\nContent-Length: " + std::to_string(reply.body.size()) + "\r\n\r\n" +
                reply.body;
            if (SSL_write(ssl, response.data(), static_cast<int>(response.size())) <= 0) return;
        }
    }

    Handler handler_;
    SSL_CTX* context_ = nullptr;
    int listener_ = -1;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<int> connections_{0};
    std::atomic<int> requests_{0};
    static std::size_t ContentLength(const std::string& head) {
        std::string lower = head;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const std::size_t at = lower.find("\r\ncontent-length:");
        return at == std::string::npos ? 0 : std::stoul(head.substr(at + 17));
    }

    mutable std::mutex head_lock_;
    std::string last_head_;
    std::string last_body_;
    std::thread thread_;
};

class LocalConnectProxy {
public:
    LocalConnectProxy() {
        listener_ = ListenLocal(16, &port_);
        thread_ = std::thread([this] { Serve(); });
    }
    ~LocalConnectProxy() {
        stop_ = true;
        thread_.join();
        ::close(listener_);
    }
    LocalConnectProxy(const LocalConnectProxy&) = delete;
    LocalConnectProxy& operator=(const LocalConnectProxy&) = delete;

    std::uint16_t port() const { return port_; }
    int tunnels() const { return tunnels_; }

private:
    void Serve() {
        while (WaitReadable(listener_, stop_)) {
            const int client = ::accept4(listener_, nullptr, nullptr, SOCK_CLOEXEC);
            if (client >= 0) Tunnel(client);
            if (client >= 0) ::close(client);
        }
    }

    void Tunnel(int client) {
        std::string head;
        char buffer[4096];
        while (head.find("\r\n\r\n") == std::string::npos) {
            if (!WaitReadable(client, stop_)) return;
            const ssize_t got = ::read(client, buffer, sizeof buffer);
            if (got <= 0) return;
            head.append(buffer, static_cast<std::size_t>(got));
        }
        if (!head.starts_with("CONNECT 127.0.0.1:")) return;
        const int target_port = std::stoi(head.substr(18));
        const int upstream = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(static_cast<std::uint16_t>(target_port));
        if (::connect(upstream, reinterpret_cast<sockaddr*>(&address), sizeof address) != 0) {
            ::close(upstream);
            return;
        }
        ++tunnels_;
        constexpr std::string_view kOk = "HTTP/1.1 200 Connection established\r\n\r\n";
        if (::write(client, kOk.data(), kOk.size()) < 0) {
            ::close(upstream);
            return;
        }
        pollfd ends[2] = {{client, POLLIN, 0}, {upstream, POLLIN, 0}};
        while (!stop_) {
            if (::poll(ends, 2, 20) < 0) break;
            bool closed = false;
            for (int side = 0; side < 2; ++side) {
                if ((ends[side].revents & (POLLIN | POLLHUP)) == 0) continue;
                const ssize_t got = ::read(ends[side].fd, buffer, sizeof buffer);
                if (got <= 0 || ::write(ends[1 - side].fd, buffer, static_cast<std::size_t>(got)) != got) closed = true;
            }
            if (closed) break;
        }
        ::close(upstream);
    }

    int listener_ = -1;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::atomic<int> tunnels_{0};
    std::thread thread_;
};

}
