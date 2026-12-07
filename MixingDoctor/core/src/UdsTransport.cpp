#include "md/UdsTransport.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace md {

namespace {

constexpr std::size_t kMaxClientTxQueue = 128;
constexpr std::size_t kMaxServerClientTxQueue = 64;
constexpr int kPollTimeoutMs = 25;

bool setNonBlockingAndCloexec(int fd) noexcept {
    const int fl = ::fcntl(fd, F_GETFL, 0);
    if (fl < 0 || ::fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0) {
        return false;
    }
    const int fdFl = ::fcntl(fd, F_GETFD, 0);
    if (fdFl < 0 || ::fcntl(fd, F_SETFD, fdFl | FD_CLOEXEC) < 0) {
        return false;
    }
    return true;
}

void setNoSigPipe(int fd) noexcept {
#ifdef SO_NOSIGPIPE
    int one = 1;
    (void)::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
    (void)fd;
#endif
}

ssize_t sendNoSigPipe(int fd, const void* buf, std::size_t len) noexcept {
#ifdef MSG_NOSIGNAL
    return ::send(fd, buf, len, MSG_NOSIGNAL);
#else
    return ::send(fd, buf, len, 0);
#endif
}

void closePipeLocked(int (&pipeFds)[2], std::mutex& wakeMutex) noexcept {
    std::lock_guard<std::mutex> lock(wakeMutex);
    if (pipeFds[0] >= 0) {
        ::close(pipeFds[0]);
        pipeFds[0] = -1;
    }
    if (pipeFds[1] >= 0) {
        ::close(pipeFds[1]);
        pipeFds[1] = -1;
    }
}

void openPipeLocked(int (&pipeFds)[2], std::mutex& wakeMutex) noexcept {
    closePipeLocked(pipeFds, wakeMutex);
    int fds[2]{-1, -1};
    if (::pipe(fds) == 0) {
        if (!setNonBlockingAndCloexec(fds[0]) || !setNonBlockingAndCloexec(fds[1])) {
            ::close(fds[0]);
            ::close(fds[1]);
            return;
        }
        std::lock_guard<std::mutex> lock(wakeMutex);
        pipeFds[0] = fds[0];
        pipeFds[1] = fds[1];
    }
}

void signalPipeLocked(const int (&pipeFds)[2], std::mutex& wakeMutex) noexcept {
    std::lock_guard<std::mutex> lock(wakeMutex);
    if (pipeFds[1] >= 0) {
        const uint8_t b = 1;
        (void)::write(pipeFds[1], &b, 1);
    }
}

void drainPipeReadEnd(int readFd) noexcept {
    if (readFd >= 0) {
        std::array<uint8_t, 64> buf{};
        while (::read(readFd, buf.data(), buf.size()) > 0) {
        }
    }
}

bool verifyPeerUid(int clientFd) noexcept {
    const uid_t myUid = ::geteuid();
#if defined(__APPLE__)
    uid_t peerUid = 0;
    gid_t peerGid = 0;
    if (::getpeereid(clientFd, &peerUid, &peerGid) != 0) {
        return false;
    }
    return peerUid == myUid;
#elif defined(__linux__)
    struct ucred cred{};
    socklen_t len = sizeof(cred);
    if (::getsockopt(clientFd, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0) {
        return false;
    }
    return cred.uid == myUid;
#else
    (void)clientFd;
    (void)myUid;
    return true;
#endif
}

bool ensurePrivateDirectory(const std::string& dir, std::string& errOut) {
    struct stat st{};
    if (::lstat(dir.c_str(), &st) == 0) {
        if (S_ISLNK(st.st_mode)) {
            errOut = "Socket directory is a symlink (rejected): " + dir;
            return false;
        }
        if (!S_ISDIR(st.st_mode)) {
            errOut = "Socket path exists and is not a directory: " + dir;
            return false;
        }
        if (st.st_uid != ::geteuid()) {
            errOut = "Socket directory owned by different UID: " + dir;
            return false;
        }
        if ((st.st_mode & 0777) != 0700) {
            if (::chmod(dir.c_str(), 0700) != 0) {
                errOut = "Failed to tighten directory permissions to 0700: " + dir;
                return false;
            }
        }
        return true;
    }

    if (::mkdir(dir.c_str(), 0700) == 0) {
        return true;
    }
    if (errno == EEXIST) {
        return ensurePrivateDirectory(dir, errOut);
    }
    errOut = "mkdir(" + dir + ") failed: errno=" + std::to_string(errno);
    return false;
}

std::vector<uint8_t> serializePacket(protocol::MessageType type,
                                     uint32_t seq,
                                     const void* payload,
                                     uint32_t payloadBytes) {
    std::vector<uint8_t> out(sizeof(protocol::PacketHeader) + payloadBytes);
    protocol::PacketHeader hdr{};
    hdr.magic = protocol::kProtocolMagic;
    hdr.protocolVersion = protocol::kProtocolVersion;
    hdr.messageType = static_cast<uint16_t>(type);
    hdr.payloadBytes = payloadBytes;
    hdr.sequenceNumber = seq;
    std::memcpy(out.data(), &hdr, sizeof(hdr));
    if (payloadBytes > 0 && payload != nullptr) {
        std::memcpy(out.data() + sizeof(hdr), payload, payloadBytes);
    }
    return out;
}

enum class ParseResult {
    Ok = 0,
    NeedMoreData,
    ProtocolError
};

ParseResult tryExtractPacket(std::vector<uint8_t>& rxBuffer, RawPacket& outPacket) {
    if (rxBuffer.size() < sizeof(protocol::PacketHeader)) {
        return ParseResult::NeedMoreData;
    }

    protocol::PacketHeader hdr{};
    std::memcpy(&hdr, rxBuffer.data(), sizeof(hdr));

    if (hdr.magic != protocol::kProtocolMagic ||
        hdr.protocolVersion != protocol::kProtocolVersion ||
        hdr.payloadBytes > protocol::kMaxPacketPayloadBytes) {
        return ParseResult::ProtocolError;
    }

    const std::size_t totalBytes = sizeof(protocol::PacketHeader) + static_cast<std::size_t>(hdr.payloadBytes);
    if (rxBuffer.size() < totalBytes) {
        return ParseResult::NeedMoreData;
    }

    outPacket.header = hdr;
    outPacket.payload.resize(hdr.payloadBytes);
    if (hdr.payloadBytes > 0) {
        std::memcpy(outPacket.payload.data(),
                    rxBuffer.data() + sizeof(protocol::PacketHeader),
                    hdr.payloadBytes);
    }
    rxBuffer.erase(rxBuffer.begin(), rxBuffer.begin() + static_cast<std::ptrdiff_t>(totalBytes));
    return ParseResult::Ok;
}

std::string stripTrailingSlashes(std::string s) {
    while (s.size() > 1 && s.back() == '/') {
        s.pop_back();
    }
    return s;
}

} // namespace

SocketPathResolution resolveAndPrepareSocketPaths(uint16_t sessionGroupId,
                                                  const std::string& overrideDir) {
    SocketPathResolution result;
    if (sessionGroupId < 1u || sessionGroupId > 4u) {
        result.valid = false;
        result.diagnostic = "Invalid sessionGroupId (must be 1..4): " + std::to_string(sessionGroupId);
        return result;
    }
    const std::string uidStr = std::to_string(static_cast<unsigned long>(::geteuid()));

    std::vector<std::string> candidates;
    if (!overrideDir.empty()) {
        candidates.push_back(stripTrailingSlashes(overrideDir));
    } else {
        candidates.push_back("/tmp/md_" + uidStr);

        if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != '\0') {
#if defined(__APPLE__)
            candidates.push_back(stripTrailingSlashes(std::string(home)) + "/Library/Caches/md");
#else
            candidates.push_back(stripTrailingSlashes(std::string(home)) + "/.cache/md");
#endif
        }

#if defined(__APPLE__)
        char darwinTmp[256]{};
        const std::size_t len = ::confstr(_CS_DARWIN_USER_TEMP_DIR, darwinTmp, sizeof(darwinTmp));
        if (len > 0 && len < sizeof(darwinTmp)) {
            candidates.push_back(stripTrailingSlashes(std::string(darwinTmp)) + "/md");
        }
#endif
    }

    constexpr std::size_t kMaxSunPath = sizeof(sockaddr_un::sun_path);
    std::string diagLog;

    for (const auto& dir : candidates) {
        const std::string sock = dir + "/g" + std::to_string(sessionGroupId) + ".sock";
        const std::string lock = dir + "/g" + std::to_string(sessionGroupId) + ".lock";

        if (sock.size() + 1 > kMaxSunPath) {
            diagLog += "[skip >sun_path] " + sock + "; ";
            continue;
        }

        std::string dirErr;
        if (!ensurePrivateDirectory(dir, dirErr)) {
            diagLog += "[err] " + dirErr + "; ";
            continue;
        }

        result.directory = dir;
        result.socketPath = sock;
        result.lockPath = lock;
        result.valid = true;
        result.diagnostic = diagLog + "[selected] " + sock;
        return result;
    }

    result.valid = false;
    result.diagnostic = diagLog.empty() ? "No socket directory candidates available" : diagLog;
    return result;
}

// ============================================================================
// UdsServer
// ============================================================================

UdsServer::~UdsServer() {
    if (isOnWorkerThread()) {
        // Destroying UdsServer from inside its own worker thread cannot safely join
        // and would corrupt live member state or invoke std::terminate().
        std::abort();
    }
    stop();
}

void UdsServer::setCallbacks(ServerPacketCallback onPacket, ServerDisconnectCallback onDisconnect) {
    std::lock_guard<std::mutex> lock(callbackMutex_);
    onPacket_ = std::move(onPacket);
    onDisconnect_ = std::move(onDisconnect);
}

bool UdsServer::isOnWorkerThread() const noexcept {
    std::lock_guard<std::mutex> lock(workerIdMutex_);
    return workerId_ != std::thread::id{} && workerId_ == std::this_thread::get_id();
}

void UdsServer::openWakePipe() noexcept {
    openPipeLocked(wakePipe_, wakeMutex_);
}

void UdsServer::closeWakePipe() noexcept {
    closePipeLocked(wakePipe_, wakeMutex_);
}

void UdsServer::signalWakePipe() noexcept {
    signalPipeLocked(wakePipe_, wakeMutex_);
}

void UdsServer::drainWakePipe() noexcept {
    drainPipeReadEnd(wakePipe_[0]);
}

TransportBindStatus UdsServer::start(uint16_t sessionGroupId, const std::string& overrideDir) {
    if (isOnWorkerThread()) {
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        return TransportBindStatus::SocketError;
    }

    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    stopLocked();

    if (sessionGroupId < 1u || sessionGroupId > 4u) {
        std::lock_guard<std::mutex> lock(stateMutex_);
        diagnostic_ = "Invalid sessionGroupId (must be 1..4): " + std::to_string(sessionGroupId);
        socketPath_.clear();
        lockPath_.clear();
        bindStatus_.store(TransportBindStatus::SocketError, std::memory_order_release);
        return TransportBindStatus::SocketError;
    }

    const SocketPathResolution paths = resolveAndPrepareSocketPaths(sessionGroupId, overrideDir);
    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        diagnostic_ = paths.diagnostic;
        if (!paths.valid) {
            socketPath_.clear();
            lockPath_.clear();
            bindStatus_.store(TransportBindStatus::PermissionError, std::memory_order_release);
            return TransportBindStatus::PermissionError;
        }
        socketPath_ = paths.socketPath;
        lockPath_ = paths.lockPath;
    }

    lockFd_ = ::open(paths.lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lockFd_ < 0) {
        bindStatus_.store(TransportBindStatus::PermissionError, std::memory_order_release);
        return TransportBindStatus::PermissionError;
    }

    if (::flock(lockFd_, LOCK_EX | LOCK_NB) != 0) {
        const int err = errno;
        ::close(lockFd_);
        lockFd_ = -1;
        const auto status = (err == EWOULDBLOCK || err == EAGAIN)
                                ? TransportBindStatus::GroupConflict
                                : TransportBindStatus::PermissionError;
        bindStatus_.store(status, std::memory_order_release);
        return status;
    }

    // Lock is held: any existing socket file on disk is stale from a prior crashed server
    ownsSocketAndLock_ = true;
    (void)::unlink(paths.socketPath.c_str());

    listenFd_ = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (listenFd_ < 0) {
        cleanupSocketAndLock();
        bindStatus_.store(TransportBindStatus::SocketError, std::memory_order_release);
        return TransportBindStatus::SocketError;
    }

    setNoSigPipe(listenFd_);
    if (!setNonBlockingAndCloexec(listenFd_)) {
        cleanupSocketAndLock();
        bindStatus_.store(TransportBindStatus::SocketError, std::memory_order_release);
        return TransportBindStatus::SocketError;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (paths.socketPath.size() + 1 > sizeof(addr.sun_path)) {
        cleanupSocketAndLock();
        bindStatus_.store(TransportBindStatus::PathTooLong, std::memory_order_release);
        return TransportBindStatus::PathTooLong;
    }
    std::memcpy(addr.sun_path, paths.socketPath.c_str(), paths.socketPath.size() + 1);

    if (::bind(listenFd_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        cleanupSocketAndLock();
        bindStatus_.store(TransportBindStatus::SocketError, std::memory_order_release);
        return TransportBindStatus::SocketError;
    }

    (void)::chmod(paths.socketPath.c_str(), 0600);

    if (::listen(listenFd_, 64) != 0) {
        cleanupSocketAndLock();
        bindStatus_.store(TransportBindStatus::SocketError, std::memory_order_release);
        return TransportBindStatus::SocketError;
    }

    openWakePipe();
    stopRequested_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);
    bindStatus_.store(TransportBindStatus::Ok, std::memory_order_release);
    workerActive_.store(true, std::memory_order_release);
    workerJoined_.store(false, std::memory_order_release);

    {
        std::lock_guard<std::mutex> idLock(workerIdMutex_);
        worker_ = std::thread(&UdsServer::runLoop, this);
        workerId_ = worker_.get_id();
    }
    return TransportBindStatus::Ok;
}

void UdsServer::requestStop() noexcept {
    stopRequested_.store(true, std::memory_order_release);
    signalWakePipe();
}

void UdsServer::stop() noexcept {
    if (isOnWorkerThread()) {
        // Safe self-stop degradation: request cooperative shutdown without detaching,
        // without locking lifecycleMutex_, and without closing live fds under runLoop().
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        requestStop();
        return;
    }

    std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
    stopLocked();
}

void UdsServer::stopLocked() noexcept {
    running_.store(false, std::memory_order_release);
    stopRequested_.store(true, std::memory_order_release);
    signalWakePipe();

    if (worker_.joinable()) {
        worker_.join();
    }

    {
        std::lock_guard<std::mutex> idLock(workerIdMutex_);
        workerId_ = std::thread::id{};
    }
    workerActive_.store(false, std::memory_order_release);
    workerJoined_.store(true, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lock(stateMutex_);
        for (auto& [id, conn] : clients_) {
            (void)id;
            if (conn.fd >= 0) {
                ::close(conn.fd);
                conn.fd = -1;
            }
        }
        clients_.clear();
        activeConnCount_.store(0, std::memory_order_release);
    }

    {
        std::lock_guard<std::mutex> lock(outboundMutex_);
        outboundQueue_.clear();
    }

    cleanupSocketAndLock();
    closeWakePipe();
}

void UdsServer::cleanupSocketAndLock() noexcept {
    if (listenFd_ >= 0) {
        ::close(listenFd_);
        listenFd_ = -1;
    }
    if (ownsSocketAndLock_ && !socketPath_.empty()) {
        (void)::unlink(socketPath_.c_str());
    }
    ownsSocketAndLock_ = false;
    if (lockFd_ >= 0) {
        (void)::flock(lockFd_, LOCK_UN);
        ::close(lockFd_);
        lockFd_ = -1;
    }
}

bool UdsServer::sendToConnection(uint64_t connectionId,
                                 protocol::MessageType type,
                                 const void* payload,
                                 uint32_t payloadBytes) {
    if (stopRequested_.load(std::memory_order_acquire) ||
        !running_.load(std::memory_order_acquire) ||
        payloadBytes > protocol::kMaxPacketPayloadBytes ||
        (payloadBytes > 0 && payload == nullptr)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(outboundMutex_);
    if (stopRequested_.load(std::memory_order_acquire) ||
        !running_.load(std::memory_order_acquire) ||
        outboundQueue_.size() >= 1024) {
        return false;
    }
    auto bytes = serializePacket(type, txSeq_++, payload, payloadBytes);
    outboundQueue_.push_back(OutboundItem{connectionId, std::move(bytes)});
    signalWakePipe();
    return true;
}

std::string UdsServer::resolvedSocketPath() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return socketPath_;
}

TransportBindStatus UdsServer::lastBindStatus() const noexcept {
    return bindStatus_.load(std::memory_order_acquire);
}

std::size_t UdsServer::activeConnectionCount() const noexcept {
    return activeConnCount_.load(std::memory_order_acquire);
}

std::string UdsServer::diagnosticLog() const {
    std::lock_guard<std::mutex> lock(stateMutex_);
    return diagnostic_;
}

bool UdsServer::isStopRequested() const noexcept {
    return stopRequested_.load(std::memory_order_acquire);
}

bool UdsServer::hasActiveWorker() const noexcept {
    return workerActive_.load(std::memory_order_acquire);
}

bool UdsServer::isWorkerJoined() const noexcept {
    return workerJoined_.load(std::memory_order_acquire);
}

uint64_t UdsServer::selfStopAttemptCount() const noexcept {
    return selfStopAttempts_.load(std::memory_order_relaxed);
}

void UdsServer::drainOutboundQueueIntoClients() {
    std::deque<OutboundItem> pending;
    {
        std::lock_guard<std::mutex> lock(outboundMutex_);
        pending.swap(outboundQueue_);
    }

    for (auto& item : pending) {
        auto it = clients_.find(item.connId);
        if (it != clients_.end() && !it->second.closing) {
            if (it->second.txQueue.size() < kMaxServerClientTxQueue) {
                it->second.txQueue.push_back(std::move(item.bytes));
            }
        }
    }
}

void UdsServer::runLoop() {
    {
        std::lock_guard<std::mutex> idLock(workerIdMutex_);
    }

    std::vector<pollfd> pollFds;
    std::vector<uint64_t> pollConnIds;

    while (!stopRequested_.load(std::memory_order_acquire)) {
        drainOutboundQueueIntoClients();

        pollFds.clear();
        pollConnIds.clear();

        pollFds.push_back(pollfd{listenFd_, POLLIN, 0});
        pollConnIds.push_back(0);

        const bool hasWakePipe = (wakePipe_[0] >= 0);
        if (hasWakePipe) {
            pollFds.push_back(pollfd{wakePipe_[0], POLLIN, 0});
            pollConnIds.push_back(0);
        }
        const std::size_t clientPollStart = pollFds.size();

        for (const auto& [id, conn] : clients_) {
            if (conn.fd < 0 || conn.closing) {
                continue;
            }
            short events = POLLIN;
            if (!conn.txQueue.empty()) {
                events = static_cast<short>(events | POLLOUT);
            }
            pollFds.push_back(pollfd{conn.fd, events, 0});
            pollConnIds.push_back(id);
        }

        const int ready = ::poll(pollFds.data(), static_cast<nfds_t>(pollFds.size()), kPollTimeoutMs);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        if (hasWakePipe && (pollFds[1].revents & POLLIN) != 0) {
            drainWakePipe();
        }

        if (stopRequested_.load(std::memory_order_acquire)) {
            break;
        }

        if ((pollFds[0].revents & POLLIN) != 0) {
            acceptPendingClients();
        }

        std::vector<uint64_t> closedIds;
        for (std::size_t idx = clientPollStart; idx < pollFds.size(); ++idx) {
            if (stopRequested_.load(std::memory_order_acquire)) {
                break;
            }
            const uint64_t connId = pollConnIds[idx];
            auto it = clients_.find(connId);
            if (it == clients_.end()) {
                continue;
            }
            const short rev = pollFds[idx].revents;
            if ((rev & (POLLERR | POLLNVAL)) != 0) {
                it->second.closing = true;
            } else {
                if ((rev & (POLLIN | POLLHUP)) != 0) {
                    handleClientReadable(it->second);
                }
                if (!stopRequested_.load(std::memory_order_acquire) &&
                    !it->second.closing && (rev & POLLOUT) != 0) {
                    handleClientWritable(it->second);
                }
            }

            if (it->second.closing) {
                closedIds.push_back(connId);
            }
        }

        for (uint64_t id : closedIds) {
            auto it = clients_.find(id);
            if (it != clients_.end()) {
                if (it->second.fd >= 0) {
                    ::close(it->second.fd);
                }
                clients_.erase(it);
                activeConnCount_.store(clients_.size(), std::memory_order_release);
                if (!stopRequested_.load(std::memory_order_acquire)) {
                    ServerDisconnectCallback discCb;
                    {
                        std::lock_guard<std::mutex> lock(callbackMutex_);
                        discCb = onDisconnect_;
                    }
                    if (discCb) {
                        discCb(id);
                    }
                }
            }
        }
    }

    running_.store(false, std::memory_order_release);
    workerActive_.store(false, std::memory_order_release);
}

void UdsServer::acceptPendingClients() {
    for (;;) {
        const int clientFd = ::accept(listenFd_, nullptr, nullptr);
        if (clientFd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
                break;
            }
            break;
        }

        setNoSigPipe(clientFd);
        if (!setNonBlockingAndCloexec(clientFd) || !verifyPeerUid(clientFd)) {
            ::close(clientFd);
            continue;
        }

        ClientConn conn;
        conn.id = nextConnId_++;
        conn.fd = clientFd;
        clients_.emplace(conn.id, std::move(conn));
        activeConnCount_.store(clients_.size(), std::memory_order_release);
    }
}

void UdsServer::handleClientReadable(ClientConn& conn) {
    std::array<uint8_t, 4096> temp{};
    for (;;) {
        const ssize_t n = ::recv(conn.fd, temp.data(), temp.size(), 0);
        if (n > 0) {
            const std::size_t count = static_cast<std::size_t>(n);
            if (conn.rxBuffer.size() + count > 65536u) {
                conn.closing = true;
                return;
            }
            conn.rxBuffer.insert(conn.rxBuffer.end(), temp.data(), temp.data() + count);

            for (;;) {
                RawPacket pkt;
                const ParseResult pr = tryExtractPacket(conn.rxBuffer, pkt);
                if (pr == ParseResult::NeedMoreData) {
                    break;
                }
                if (pr == ParseResult::ProtocolError) {
                    conn.closing = true;
                    return;
                }
                ServerPacketCallback pktCb;
                {
                    std::lock_guard<std::mutex> lock(callbackMutex_);
                    pktCb = onPacket_;
                }
                if (pktCb) {
                    pktCb(conn.id, pkt);
                }
                if (stopRequested_.load(std::memory_order_acquire)) {
                    return;
                }
            }
        } else if (n == 0) {
            conn.closing = true;
            return;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return;
            }
            if (errno == EINTR) {
                continue;
            }
            conn.closing = true;
            return;
        }
    }
}

void UdsServer::handleClientWritable(ClientConn& conn) {
    while (!conn.txQueue.empty()) {
        const auto& front = conn.txQueue.front();
        const std::size_t remaining = front.size() - conn.txHeadOffset;
        const ssize_t sent = sendNoSigPipe(conn.fd, front.data() + conn.txHeadOffset, remaining);
        if (sent > 0) {
            conn.txHeadOffset += static_cast<std::size_t>(sent);
            if (conn.txHeadOffset >= front.size()) {
                conn.txQueue.pop_front();
                conn.txHeadOffset = 0;
            }
        } else if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            return;
        } else if (sent < 0 && errno == EINTR) {
            continue;
        } else {
            conn.closing = true;
            return;
        }
    }
}

// ============================================================================
// UdsClient
// ============================================================================

UdsClient::~UdsClient() {
    if (isOnWorkerThread()) {
        // Destroying UdsClient from inside its own worker thread cannot safely join
        // and would corrupt live member state or invoke std::terminate().
        std::abort();
    }
    stop();
}

void UdsClient::setCallbacks(ClientPacketCallback onPacket, ClientStateCallback onStateChange) {
    std::lock_guard<std::mutex> lock(callbackMutex_);
    onPacket_ = std::move(onPacket);
    onStateChange_ = std::move(onStateChange);
}

void UdsClient::setReconnectBackoffMs(int ms) noexcept {
    reconnectBackoffMs_.store(std::clamp(ms, 20, 10000), std::memory_order_release);
}

bool UdsClient::isOnWorkerThread() const noexcept {
    std::lock_guard<std::mutex> lock(workerIdMutex_);
    return workerId_ != std::thread::id{} && workerId_ == std::this_thread::get_id();
}

void UdsClient::start(uint16_t sessionGroupId, const std::string& overrideDir) {
    if (isOnWorkerThread()) {
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        return;
    }

    std::unique_lock<std::mutex> lifeLock(lifecycleMutex_);
    stopLocked();

    if (sessionGroupId < 1u || sessionGroupId > 4u) {
        {
            std::lock_guard<std::mutex> lock(txMutex_);
            socketPath_.clear();
        }
        lifeLock.unlock();
        setState(ClientConnectionState::Disconnected);
        return;
    }

    sessionGroupId_ = sessionGroupId;
    overrideDir_ = overrideDir;

    const SocketPathResolution paths = resolveAndPrepareSocketPaths(sessionGroupId_, overrideDir_);
    {
        std::lock_guard<std::mutex> lock(txMutex_);
        socketPath_ = paths.valid ? paths.socketPath : std::string{};
        txQueue_.clear();
        txHeadOffset_ = 0;
    }

    openWakePipe();
    rxBuffer_.clear();
    droppedTxPackets_.store(0, std::memory_order_relaxed);
    stopRequested_.store(false, std::memory_order_release);
    state_.store(ClientConnectionState::Disconnected, std::memory_order_release);
    workerActive_.store(true, std::memory_order_release);
    workerJoined_.store(false, std::memory_order_release);

    {
        std::lock_guard<std::mutex> idLock(workerIdMutex_);
        worker_ = std::thread(&UdsClient::runLoop, this);
        workerId_ = worker_.get_id();
    }
}

void UdsClient::requestStop() noexcept {
    stopRequested_.store(true, std::memory_order_release);
    signalWakePipe();
    txDrainedCv_.notify_all();
}

void UdsClient::stop() noexcept {
    if (isOnWorkerThread()) {
        // Safe self-stop degradation: request cooperative shutdown without detaching,
        // without locking lifecycleMutex_, and without closing live fds/buffers under runLoop().
        selfStopAttempts_.fetch_add(1u, std::memory_order_relaxed);
        requestStop();
        return;
    }

    bool notifyDisconnected = false;
    {
        std::lock_guard<std::mutex> lifeLock(lifecycleMutex_);
        const ClientConnectionState prev = state_.load(std::memory_order_acquire);
        stopLocked();
        notifyDisconnected = (prev != ClientConnectionState::Disconnected);
    }
    if (notifyDisconnected) {
        txDrainedCv_.notify_all();
        ClientStateCallback cb;
        {
            std::lock_guard<std::mutex> lock(callbackMutex_);
            cb = onStateChange_;
        }
        if (cb) {
            cb(ClientConnectionState::Disconnected);
        }
    }
}

void UdsClient::stopLocked() noexcept {
    stopRequested_.store(true, std::memory_order_release);
    signalWakePipe();
    txDrainedCv_.notify_all();

    if (worker_.joinable()) {
        worker_.join();
    }

    {
        std::lock_guard<std::mutex> idLock(workerIdMutex_);
        workerId_ = std::thread::id{};
    }
    workerActive_.store(false, std::memory_order_release);
    workerJoined_.store(true, std::memory_order_release);

    closeFd();
    closeWakePipe();
    {
        std::lock_guard<std::mutex> lock(txMutex_);
        txQueue_.clear();
        txHeadOffset_ = 0;
    }
    txDrainedCv_.notify_all();
    rxBuffer_.clear();
    state_.store(ClientConnectionState::Disconnected, std::memory_order_release);
}

bool UdsClient::sendPacket(protocol::MessageType type,
                           const void* payload,
                           uint32_t payloadBytes) {
    if (payloadBytes > protocol::kMaxPacketPayloadBytes ||
        (payloadBytes > 0 && payload == nullptr)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(txMutex_);
    if (stopRequested_.load(std::memory_order_acquire) ||
        state_.load(std::memory_order_acquire) != ClientConnectionState::Connected) {
        return false;
    }
    if (txQueue_.size() >= kMaxClientTxQueue) {
        droppedTxPackets_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    txQueue_.push_back(serializePacket(type, txSeq_++, payload, payloadBytes));
    signalWakePipe();
    return true;
}

bool UdsClient::waitUntilTxDrained(int timeoutMs) noexcept {
    std::unique_lock<std::mutex> lock(txMutex_);
    return txDrainedCv_.wait_for(
        lock,
        std::chrono::milliseconds(std::max(timeoutMs, 0)),
        [this] {
            return txQueue_.empty() ||
                   stopRequested_.load(std::memory_order_acquire) ||
                   state_.load(std::memory_order_acquire) != ClientConnectionState::Connected;
        });
}

ClientConnectionState UdsClient::connectionState() const noexcept {
    return state_.load(std::memory_order_acquire);
}

std::string UdsClient::resolvedSocketPath() const {
    std::lock_guard<std::mutex> lock(txMutex_);
    return socketPath_;
}

uint64_t UdsClient::droppedTxPackets() const noexcept {
    return droppedTxPackets_.load(std::memory_order_relaxed);
}

bool UdsClient::isStopRequested() const noexcept {
    return stopRequested_.load(std::memory_order_acquire);
}

bool UdsClient::hasActiveWorker() const noexcept {
    return workerActive_.load(std::memory_order_acquire);
}

bool UdsClient::isWorkerJoined() const noexcept {
    return workerJoined_.load(std::memory_order_acquire);
}

uint64_t UdsClient::selfStopAttemptCount() const noexcept {
    return selfStopAttempts_.load(std::memory_order_relaxed);
}

void UdsClient::setState(ClientConnectionState next) {
    const ClientConnectionState prev = state_.exchange(next, std::memory_order_acq_rel);
    if (prev != next) {
        txDrainedCv_.notify_all();
        ClientStateCallback cb;
        {
            std::lock_guard<std::mutex> lock(callbackMutex_);
            cb = onStateChange_;
        }
        if (cb) {
            cb(next);
        }
    }
}

void UdsClient::closeFd() noexcept {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

void UdsClient::openWakePipe() noexcept {
    openPipeLocked(wakePipe_, wakeMutex_);
}

void UdsClient::closeWakePipe() noexcept {
    closePipeLocked(wakePipe_, wakeMutex_);
}

void UdsClient::signalWakePipe() noexcept {
    signalPipeLocked(wakePipe_, wakeMutex_);
}

void UdsClient::drainWakePipe() noexcept {
    drainPipeReadEnd(wakePipe_[0]);
}

bool UdsClient::tryConnectOnce() {
    const SocketPathResolution paths = resolveAndPrepareSocketPaths(sessionGroupId_, overrideDir_);
    if (!paths.valid) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(txMutex_);
        socketPath_ = paths.socketPath;
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }

    setNoSigPipe(fd);
    if (!setNonBlockingAndCloexec(fd)) {
        ::close(fd);
        return false;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (paths.socketPath.size() + 1 > sizeof(addr.sun_path)) {
        ::close(fd);
        return false;
    }
    std::memcpy(addr.sun_path, paths.socketPath.c_str(), paths.socketPath.size() + 1);

    if (::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0) {
        fd_ = fd;
        return true;
    }

    if (errno == EINPROGRESS) {
        pollfd pfd{fd, POLLOUT, 0};
        const int r = ::poll(&pfd, 1, 50);
        if (r > 0) {
            int soErr = 0;
            socklen_t len = sizeof(soErr);
            if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &len) == 0 && soErr == 0) {
                fd_ = fd;
                return true;
            }
        }
    }

    ::close(fd);
    return false;
}

bool UdsClient::flushTx() {
    bool drained = false;
    {
        std::lock_guard<std::mutex> lock(txMutex_);
        while (!txQueue_.empty()) {
            const auto& front = txQueue_.front();
            const std::size_t remaining = front.size() - txHeadOffset_;
            const ssize_t sent = sendNoSigPipe(fd_, front.data() + txHeadOffset_, remaining);
            if (sent > 0) {
                txHeadOffset_ += static_cast<std::size_t>(sent);
                if (txHeadOffset_ >= front.size()) {
                    txQueue_.pop_front();
                    txHeadOffset_ = 0;
                }
            } else if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                return true;
            } else if (sent < 0 && errno == EINTR) {
                continue;
            } else {
                return false;
            }
        }
        drained = txQueue_.empty();
    }
    if (drained) {
        txDrainedCv_.notify_all();
    }
    return true;
}

bool UdsClient::readRx() {
    std::array<uint8_t, 2048> temp{};
    for (;;) {
        const ssize_t n = ::recv(fd_, temp.data(), temp.size(), 0);
        if (n > 0) {
            const std::size_t count = static_cast<std::size_t>(n);
            if (rxBuffer_.size() + count > 65536u) {
                return false;
            }
            rxBuffer_.insert(rxBuffer_.end(), temp.data(), temp.data() + count);

            for (;;) {
                RawPacket pkt;
                const ParseResult pr = tryExtractPacket(rxBuffer_, pkt);
                if (pr == ParseResult::NeedMoreData) {
                    break;
                }
                if (pr == ParseResult::ProtocolError) {
                    return false;
                }
                ClientPacketCallback pktCb;
                {
                    std::lock_guard<std::mutex> lock(callbackMutex_);
                    pktCb = onPacket_;
                }
                if (pktCb) {
                    pktCb(pkt);
                }
                if (stopRequested_.load(std::memory_order_acquire)) {
                    return true;
                }
            }
        } else if (n == 0) {
            return false;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return true;
            }
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
    }
}

void UdsClient::runLoop() {
    {
        std::lock_guard<std::mutex> idLock(workerIdMutex_);
    }

    bool everConnected = false;

    while (!stopRequested_.load(std::memory_order_acquire)) {
        if (fd_ < 0) {
            setState(everConnected ? ClientConnectionState::Reconnecting
                                   : ClientConnectionState::Connecting);
            if (stopRequested_.load(std::memory_order_acquire)) {
                break;
            }
            if (tryConnectOnce()) {
                everConnected = true;
                rxBuffer_.clear();
                {
                    std::lock_guard<std::mutex> lock(txMutex_);
                    txQueue_.clear();
                    txHeadOffset_ = 0;
                }
                if (stopRequested_.load(std::memory_order_acquire)) {
                    break;
                }
                setState(ClientConnectionState::Connected);
                continue;
            }

            if (stopRequested_.load(std::memory_order_acquire)) {
                break;
            }

            // Wait on wakePipe_ so stop() / requestStop() wakes reconnect backoff in <1 ms
            const int waitMs = reconnectBackoffMs_.load(std::memory_order_acquire);
            if (wakePipe_[0] >= 0) {
                pollfd wakePfd{wakePipe_[0], POLLIN, 0};
                const int r = ::poll(&wakePfd, 1, waitMs);
                if (r > 0 && (wakePfd.revents & POLLIN) != 0) {
                    drainWakePipe();
                }
            } else {
                int remainingMs = waitMs;
                while (remainingMs > 0 && !stopRequested_.load(std::memory_order_acquire)) {
                    const int slice = std::min(remainingMs, kPollTimeoutMs);
                    std::this_thread::sleep_for(std::chrono::milliseconds(slice));
                    remainingMs -= slice;
                }
            }
            continue;
        }

        short events = POLLIN;
        {
            std::lock_guard<std::mutex> lock(txMutex_);
            if (!txQueue_.empty()) {
                events = static_cast<short>(events | POLLOUT);
            }
        }

        pollfd pfds[2]{
            pollfd{fd_, events, 0},
            pollfd{wakePipe_[0], POLLIN, 0},
        };
        const nfds_t nfds = (wakePipe_[0] >= 0) ? 2u : 1u;
        const int ready = ::poll(pfds, nfds, kPollTimeoutMs);
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(txMutex_);
                closeFd();
            }
            if (stopRequested_.load(std::memory_order_acquire)) {
                break;
            }
            setState(ClientConnectionState::Reconnecting);
            continue;
        }

        if (nfds == 2u && (pfds[1].revents & POLLIN) != 0) {
            drainWakePipe();
        }

        if (stopRequested_.load(std::memory_order_acquire)) {
            break;
        }

        bool ok = true;
        if ((pfds[0].revents & (POLLERR | POLLNVAL)) != 0) {
            ok = false;
        } else {
            if ((pfds[0].revents & (POLLIN | POLLHUP)) != 0) {
                ok = readRx();
            }
            if (stopRequested_.load(std::memory_order_acquire)) {
                break;
            }
            if (ok) {
                bool shouldFlush = (pfds[0].revents & POLLOUT) != 0;
                if (!shouldFlush) {
                    std::lock_guard<std::mutex> lock(txMutex_);
                    shouldFlush = !txQueue_.empty();
                }
                if (shouldFlush) {
                    ok = flushTx();
                }
            }
        }

        if (stopRequested_.load(std::memory_order_acquire)) {
            break;
        }

        if (!ok) {
            {
                std::lock_guard<std::mutex> lock(txMutex_);
                closeFd();
            }
            setState(ClientConnectionState::Reconnecting);
        }
    }

    workerActive_.store(false, std::memory_order_release);
}

} // namespace md
