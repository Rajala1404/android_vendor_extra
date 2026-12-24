//
// SPDX-License-Identifier: Apache-2.0
//
// Mounts the NFS shares from /data/adb/nfs.conf on the shared storage, where apps
// see them as NFS/<folder>. A phone leaves its network all the time, and every
// access to a share without its server has to wait for a timeout. So a share is
// only mounted while its server answers, and nothing here ever waits for a server
// that is gone, because that would also keep the phone from shutting down.
//

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "nfs_shares", __VA_ARGS__)
#else
#define LOG(...) (fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))
#endif

namespace {

constexpr char kConfigDir[] = "/data/adb";
constexpr char kConfigName[] = "nfs.conf";
// The shared storage of the first user, and the bind mount of it from which
// MediaProvider serves the files to apps
constexpr char kLower[] = "/data/media/0";
constexpr char kUpper[] = "/mnt/pass_through/0/emulated/0";
constexpr char kFolder[] = "/NFS";
constexpr gid_t kMediaRw = 1023;

// Return an error instead of blocking apps forever, and never use a file system
// again whose server was given up. The labels are those of the shared storage and
// the file system it is on.
constexpr char kOptions[] =
        "softerr,timeo=100,retrans=2,nosharecache,fscontext=u:object_r:labeledfs:s0,"
        "context=u:object_r:media_rw_data_file:s0";
constexpr unsigned long kFlags = MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_NOATIME;

using std::chrono::milliseconds;
using std::chrono::seconds;
using std::chrono::steady_clock;

constexpr milliseconds kAnswerTimeout = seconds(3);
// Changes of the network come in bursts
constexpr milliseconds kSettle = seconds(3);
// How long the servers have at shutdown to save everything. Android gives all
// services three seconds to end.
constexpr milliseconds kPatience(1500);
constexpr milliseconds kForever(-1);

// These only count the time in which the phone is awake and do not wake it up.
// A share goes away with the second failure, so that short gaps do not interrupt
// it. Addresses and name servers often come later than a change of the network.
constexpr milliseconds kCheck = seconds(30);
constexpr milliseconds kRetry[] = {seconds(5), seconds(15), seconds(30), seconds(60), seconds(300)};

struct Share {
    std::string host;
    std::string path;
    std::string folder;
    std::string options;

    auto operator<=>(const Share&) const = default;
};

// What a folder was mounted from and the address that was used for it
struct Mounted {
    Share share;
    std::string address;
};

std::string configPath() {
    return std::string(kConfigDir) + "/" + kConfigName;
}

std::string option(const std::string& options, const std::string& name) {
    std::istringstream stream(options);
    for (std::string item; std::getline(stream, item, ',');) {
        if (item.starts_with(name + "=")) return item.substr(name.size() + 1);
    }
    return "";
}

// Lines like "nas:/export/media  media  ro" or "[2001:db8::1]:/media  media"
std::vector<Share> readConfig() {
    std::vector<Share> shares;
    std::ifstream file(configPath());
    for (std::string line; std::getline(file, line);) {
        std::istringstream stream(line);
        std::string source, folder, options;
        stream >> source >> folder >> options;
        if (source.empty() || source[0] == '#') continue;

        const size_t separator = source.find(":/");
        std::string host = source.substr(0, separator);
        if (host.starts_with('[') && host.ends_with(']')) host = host.substr(1, host.size() - 2);
        if (separator == std::string::npos || host.empty() || folder.empty() ||
            folder[0] == '.' || folder.find('/') != std::string::npos) {
            LOG("Ignoring the line \"%s\"", line.c_str());
            continue;
        }
        shares.push_back({host, source.substr(separator + 1), folder, options});
    }
    return shares;
}

std::string lowerPath(const std::string& folder) {
    return std::string(kLower) + kFolder + "/" + folder;
}

// A file system of a share. It cannot end while its folder is open here, not even
// when it is unmounted. The kernel may only be told to give up a server as long as
// that is certain, because it crashes when the file system is already ending.
class FileSystem {
  public:
    explicit FileSystem(const std::string& path) : path(path) {
        fd_ = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        // The server may not allow to read it
        if (fd_ < 0) fd_ = open(path.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC);
        struct stat info;
        if (fd_ < 0 || fstat(fd_, &info) != 0) return;
        device_ = std::to_string(major(info.st_dev)) + ":" + std::to_string(minor(info.st_dev));
    }
    FileSystem(const FileSystem&) = delete;
    // The end of a file system waits for its server
    ~FileSystem() {
        if (fd_ >= 0) close(fd_);
    }

    // Waits until the server has everything that apps have written
    void save() const { syncfs(fd_); }

    // From now on, everything fails at once that waits for the server
    void giveUpServer() const {
        if (!device_.empty()) std::ofstream("/sys/fs/nfs/" + device_ + "/shutdown") << 1;
    }

    const std::string path;

  private:
    int fd_;
    std::string device_;
};

using FileSystems = std::vector<std::shared_ptr<const FileSystem>>;

std::mutex g_lock;
// The file systems of all shares, by folder
std::map<std::string, FileSystems> g_mounted;
// Those that are unmounted, but can still have something to save
FileSystems g_unmounted;
std::atomic<bool> g_ending = false;

// The paths of all mounts below <root>/NFS, by folder. The first one of a folder
// is the share itself, but a server can have more file systems below that.
std::map<std::string, std::vector<std::string>> readMounts(const std::string& root) {
    std::map<std::string, std::vector<std::string>> mounts;
    const std::string prefix = root + kFolder + "/";
    std::ifstream file("/proc/self/mountinfo");
    for (std::string line; std::getline(file, line);) {
        std::istringstream stream(line);
        std::string id, parent, device, source, escaped, target;
        stream >> id >> parent >> device >> source >> escaped;
        for (size_t i = 0; i < escaped.size(); i++) {
            const bool octal = escaped[i] == '\\' && i + 3 < escaped.size();
            target += octal ? static_cast<char>(std::stoi(escaped.substr(i + 1, 3), nullptr, 8))
                            : escaped[i];
            if (octal) i += 3;
        }
        if (!target.starts_with(prefix)) continue;
        const std::string folder = target.substr(prefix.size());
        mounts[folder.substr(0, folder.find('/'))].push_back(target);
    }
    return mounts;
}

// Opens the file systems of a share whose server has just answered
void openMounts(const std::string& folder) {
    const auto paths = readMounts(kLower)[folder];
    for (const auto& path : paths) {
        const auto hasPath = [&](const auto& item) { return item->path == path; };
        {
            std::lock_guard lock(g_lock);
            const auto& open = g_mounted[folder];
            if (std::any_of(open.begin(), open.end(), hasPath)) continue;
        }
        const auto item = std::make_shared<const FileSystem>(path);
        std::lock_guard lock(g_lock);
        g_mounted[folder].push_back(item);
    }
}

// Takes a share away from all apps at once. The rest is done by another thread,
// because it waits for the server.
void unmountShare(const std::string& folder, bool serverIsGone) {
    LOG("Unmounting %s", folder.c_str());
    FileSystems items;
    {
        std::lock_guard lock(g_lock);
        items.swap(g_mounted[folder]);
        g_unmounted.insert(g_unmounted.end(), items.begin(), items.end());
    }
    if (serverIsGone) {
        for (const auto& item : items) item->giveUpServer();
    }
    std::thread([folder, items = std::move(items)] {
        const std::string path = lowerPath(folder);
        umount2(path.c_str(), MNT_DETACH);
        rmdir(path.c_str());
        for (const auto& item : items) {
            item->save();
            std::lock_guard lock(g_lock);
            std::erase(g_unmounted, item);
        }
    }).detach();
    for (int i = 0; i < 100 && readMounts(kLower).contains(folder); i++) {
        std::this_thread::sleep_for(milliseconds(10));
    }
}

// Android's init ends all services at the same moment, so at shutdown the network
// may already be gone. This has its own thread, because the other one could be
// waiting for a server.
void endOnSignal(sigset_t signals) {
    int signal;
    sigwait(&signals, &signal);
    g_ending = true;
    const auto end = steady_clock::now() + kPatience;

    for (const auto& [folder, paths] : readMounts(kLower)) {
        LOG("Unmounting %s at the end", folder.c_str());
        std::thread([path = lowerPath(folder)] {
            umount2(path.c_str(), MNT_DETACH);
            rmdir(path.c_str());
        }).detach();
    }
    FileSystems items;
    {
        std::lock_guard lock(g_lock);
        items = g_unmounted;
        for (const auto& [folder, open] : g_mounted) {
            items.insert(items.end(), open.begin(), open.end());
        }
    }
    static std::atomic<size_t> waiting = items.size();
    for (const auto& item : items) {
        std::thread([item] {
            item->save();
            waiting--;
        }).detach();
    }
    while ((waiting > 0 || !readMounts(kLower).empty()) && steady_clock::now() < end) {
        std::this_thread::sleep_for(milliseconds(20));
    }
    // Apps can still have files open, and would keep the phone from shutting down
    // if they had to wait for the server
    for (const auto& item : items) item->giveUpServer();
    _exit(0);
}

// Whether an NFS server answers at the address. One that hangs can still accept
// connections, so this calls the procedure that does nothing.
bool answers(const addrinfo* address) {
    const int fd = socket(address->ai_family, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    const auto end = steady_clock::now() + kAnswerTimeout;
    const auto wait = [&](short events) {
        const auto left = std::chrono::duration_cast<milliseconds>(end - steady_clock::now());
        pollfd event = {.fd = fd, .events = events, .revents = 0};
        return left.count() > 0 && poll(&event, 1, left.count()) == 1;
    };

    // The length, any ID, a call, version 2 of RPC, program NFS, version 4,
    // procedure 0, and empty credentials
    const uint32_t call[] = {htonl(0x80000000 | 40), htonl(0x6e6673), 0, htonl(2), htonl(100003),
                             htonl(4), 0, 0, 0, 0, 0};
    uint32_t reply[2] = {};
    const bool answered =
            (connect(fd, address->ai_addr, address->ai_addrlen) == 0 || errno == EINPROGRESS) &&
            wait(POLLOUT) && send(fd, call, sizeof(call), MSG_NOSIGNAL) == sizeof(call) &&
            wait(POLLIN) && recv(fd, reply, sizeof(reply), 0) == sizeof(reply) &&
            reply[1] == call[1];
    close(fd);
    return answered;
}

// An address at which the share's server answers. The current one comes first, so
// that the name is only looked up when that is necessary.
std::string findServer(const Share& share, const std::string& current) {
    std::string port = option(share.options, "port");
    if (port.empty()) port = "2049";

    for (const auto& host : {current, share.host}) {
        if (host.empty()) continue;
        addrinfo hints = {};
        hints.ai_flags = host == current ? AI_NUMERICHOST : 0;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* list = nullptr;
        if (getaddrinfo(host.c_str(), port.c_str(), &hints, &list) != 0) continue;

        std::string found;
        for (const addrinfo* item = list; item && found.empty(); item = item->ai_next) {
            char name[NI_MAXHOST];
            if (getnameinfo(item->ai_addr, item->ai_addrlen, name, sizeof(name), nullptr, 0,
                            NI_NUMERICHOST) != 0) {
                continue;
            }
            // Already tried
            if (host != current && name == current) continue;
            if (answers(item)) found = name;
        }
        freeaddrinfo(list);
        if (!found.empty()) return found;
    }
    return "";
}

void giveToStorage(const std::string& path) {
    if (chown(path.c_str(), kMediaRw, kMediaRw) != 0) {
        LOG("Changing the owner of %s failed: %s", path.c_str(), strerror(errno));
    }
}

void makeFolder(const std::string& path) {
    if (mkdir(path.c_str(), 0770) == 0) giveToStorage(path);
}

bool mountShare(const Share& share, const std::string& address) {
    const std::string root = std::string(kLower) + kFolder;
    if (access(root.c_str(), F_OK) != 0) {
        makeFolder(root);
        // Keeps the media scanner from reading through all shares
        const std::string nomedia = root + "/.nomedia";
        const int fd = open(nomedia.c_str(), O_CREAT | O_WRONLY | O_CLOEXEC, 0660);
        if (fd >= 0) close(fd);
        giveToStorage(nomedia);
    }
    const std::string target = lowerPath(share.folder);
    makeFolder(target);

    const bool ipv6 = share.host.find(':') != std::string::npos;
    const std::string source = (ipv6 ? "[" + share.host + "]" : share.host) + ":" + share.path;

    std::vector<std::string> versions = {"4.2", "4.1", "4.0", "3"};
    for (const char* name : {"vers", "nfsvers"}) {
        const std::string version = option(share.options, name);
        if (!version.empty()) versions = {version};
    }
    for (const auto& version : versions) {
        std::string options = std::string(kOptions) + ",vers=" + version + ",addr=" + address;
        // Locks of version 3 need a service that Android does not have
        if (version[0] == '3') options += ",nolock";
        if (!share.options.empty()) options += "," + share.options;
        if (mount(source.c_str(), target.c_str(), "nfs", kFlags, options.c_str()) == 0) {
            if (g_ending) umount2(target.c_str(), MNT_DETACH);
            LOG("Mounted %s with version %s", share.folder.c_str(), version.c_str());
            return true;
        }
        // The server does not have this version
        if (errno != EPROTONOSUPPORT) break;
    }
    LOG("Mounting %s from %s failed: %s", share.folder.c_str(), source.c_str(), strerror(errno));
    rmdir(target.c_str());
    return false;
}

// Returns whether all shares are in the state they should be in
bool update(std::map<std::string, Mounted>& mounted, bool keepUnreachable) {
    const std::vector<Share> shares = readConfig();
    bool complete = true;

    // Mounts can disappear without this service, for example when the storage is
    // set up again after a restart of Android's user interface
    const auto lower = readMounts(kLower);
    const auto upper = readMounts(kUpper);
    for (const auto& [folder, paths] : lower) {
        // Left over from an earlier run of this service
        if (!mounted.contains(folder)) unmountShare(folder, /*serverIsGone=*/false);
    }
    for (auto entry = mounted.begin(); entry != mounted.end();) {
        const auto& [folder, mount] = *entry;
        if (lower.contains(folder) && upper.contains(folder) &&
            std::find(shares.begin(), shares.end(), mount.share) != shares.end()) {
            ++entry;
            continue;
        }
        unmountShare(folder, /*serverIsGone=*/false);
        entry = mounted.erase(entry);
    }

    for (const auto& share : shares) {
        const auto entry = mounted.find(share.folder);
        const bool isMounted = entry != mounted.end();
        const std::string address = findServer(share, isMounted ? entry->second.address : "");

        if (isMounted && address == entry->second.address) {
            openMounts(share.folder);
            continue;
        }
        if (isMounted && address.empty() && keepUnreachable) {
            complete = false;
            continue;
        }
        if (isMounted) {
            // The server may have a new address, but does not answer at the old one
            unmountShare(share.folder, /*serverIsGone=*/true);
            mounted.erase(entry);
        }
        if (!address.empty() && mountShare(share, address)) {
            mounted[share.folder] = {share, address};
            openMounts(share.folder);
        } else {
            complete = false;
        }
    }
    return complete;
}

// The network and the configuration
struct Events {
    pollfd fds[2];

    Events() {
        fds[0] = {.fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE),
                  .events = POLLIN,
                  .revents = 0};
        sockaddr_nl address = {};
        address.nl_family = AF_NETLINK;
        address.nl_groups = RTMGRP_LINK;
        bind(fds[0].fd, reinterpret_cast<sockaddr*>(&address), sizeof(address));

        fds[1] = {.fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK), .events = POLLIN, .revents = 0};
        inotify_add_watch(fds[1].fd, kConfigDir, IN_CLOSE_WRITE | IN_MOVED_TO | IN_DELETE);
    }

    // Reads everything that is there and returns whether something changed
    bool read() {
        alignas(inotify_event) char buffer[8192];
        bool changed = false;
        while (::read(fds[0].fd, buffer, sizeof(buffer)) > 0) changed = true;
        for (ssize_t size; (size = ::read(fds[1].fd, buffer, sizeof(buffer))) > 0;) {
            for (ssize_t offset = 0; offset < size;) {
                const auto* event = reinterpret_cast<const inotify_event*>(buffer + offset);
                if (event->len && strcmp(event->name, kConfigName) == 0) changed = true;
                offset += sizeof(*event) + event->len;
            }
        }
        return changed;
    }

    // Waits for a change, without a limit if the time is negative
    bool wait(milliseconds time) {
        const auto end = steady_clock::now() + time;
        while (true) {
            int left = -1;
            if (time.count() >= 0) {
                left = std::max<int64_t>(
                        0, std::chrono::duration_cast<milliseconds>(end - steady_clock::now())
                                   .count());
            }
            if (poll(fds, 2, left) == 0) return false;
            if (read()) return true;
        }
    }

    bool waitUntilSettled(milliseconds time) {
        if (!wait(time)) return false;
        while (wait(kSettle)) {
        }
        return true;
    }
};

// All phones have the same host name, but a server tells its clients apart by it
void setClientName() {
    std::string id;
    std::ifstream("/proc/sys/kernel/random/boot_id") >> id;
    std::ofstream("/sys/fs/nfs/net/nfs_client/identifier") << id;
}

}  // namespace

int main() {
    if (access(configPath().c_str(), F_OK) != 0) return 0;

    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGINT);
    sigprocmask(SIG_BLOCK, &signals, nullptr);
    std::thread(endOnSignal, signals).detach();

    umask(0);
    setClientName();

    // Before that, apps would not see the mounts
    while (access((std::string(kUpper) + "/Android").c_str(), F_OK) != 0) sleep(1);

    std::map<std::string, Mounted> mounted;
    Events events;
    size_t failures = 0;
    while (true) {
        const bool complete = update(mounted, /*keepUnreachable=*/failures == 0);
        const milliseconds time = !complete ? kRetry[std::min(failures, std::size(kRetry) - 1)]
                                  : mounted.empty() ? kForever
                                                    : kCheck;
        failures = events.waitUntilSettled(time) || complete ? 0 : failures + 1;
    }
}
