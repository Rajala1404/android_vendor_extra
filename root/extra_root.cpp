//
// SPDX-License-Identifier: Apache-2.0
//
// Root for the apps in EXTRA_ROOT_APPS. This program has two roles: init starts it as the
// root process, and the apps run it as "su", which asks the root process to run something.
//
// Only these apps find "su". The root process keeps it in a folder in memory, together with
// a socket. RootAppsService tells the root process when one of the apps starts. It then
// lays the folder over /system/xbin, but only in the view of the file system that Android
// gives to each app. Apps cannot use what is there otherwise.
//

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <grp.h>
#include <limits.h>
#include <paths.h>
#include <poll.h>
#include <pty.h>
#include <pwd.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/sendfile.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <termios.h>
#include <unistd.h>

#include <map>
#include <string>
#include <thread>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "extra_root", __VA_ARGS__)
#else
#define LOG(...) (fprintf(stderr, __VA_ARGS__), fputc('\n', stderr))
#endif

namespace {

constexpr char kVersion[] = "1:extra_root";
constexpr char kShell[] = "/system/bin/sh";
constexpr char kFolder[] = "/system/xbin";
constexpr char kSu[] = "/system/xbin/su";
constexpr char kSocket[] = "/system/xbin/.su";
// The socket for Android's system process. init creates it, see extra_root.rc
constexpr char kControl[] = "ANDROID_SOCKET_extra_root";
constexpr uid_t kSystem = 1000;
constexpr uint32_t kMaxSize = 4 << 20;

// What "su" sends together with its standard streams. The strings follow, each with its
// zero byte: the folder to start in, the program, its arguments and its environment.
struct Request {
    uint32_t size;
    uint32_t arguments;
    uid_t uid;
    // The process whose view of the file system the program gets, 0 for that of the app
    pid_t view;
    // Add the environment to the one that Android gives to its services
    uint32_t login;
    // The streams that are a terminal are one that "su" has made for the session
    uint32_t terminal;
};

bool readAll(int fd, void* data, size_t size) {
    for (size_t done = 0; done < size;) {
        const ssize_t n =
                TEMP_FAILURE_RETRY(read(fd, static_cast<char*>(data) + done, size - done));
        if (n <= 0) return false;
        done += n;
    }
    return true;
}

bool writeAll(int fd, const void* data, size_t size) {
    for (size_t done = 0; done < size;) {
        const ssize_t n =
                TEMP_FAILURE_RETRY(write(fd, static_cast<const char*>(data) + done, size - done));
        if (n < 0) return false;
        done += n;
    }
    return true;
}

sockaddr_un socketAddress() {
    sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    strcpy(address.sun_path, kSocket);
    return address;
}

// ---- su ----

int usage(int status) {
    fprintf(status == 0 ? stdout : stderr,
            "Usage: su [options] [user [command...]]\n\n"
            "  -c, --command COMMAND           run COMMAND in the shell\n"
            "  -l, --login, -                  start with a new environment\n"
            "  -M, -mm, --mount-master         see the file system like Android itself\n"
            "  -p, -m, --preserve-environment  keep HOME, SHELL, USER and LOGNAME\n"
            "  -s, --shell SHELL               use SHELL instead of %s\n"
            "  -t, --target PID                see the file system like the process PID\n"
            "  -v, -V, --version               show the version\n",
            kShell);
    return status;
}

[[noreturn]] void fail(const std::string& what) {
    fprintf(stderr, "su: %s: %s\n", what.c_str(), strerror(errno));
    exit(1);
}

bool sendRequest(int connection, const Request& request, const std::string& strings,
                 const int (&streams)[3]) {
    iovec data = {const_cast<Request*>(&request), sizeof(request)};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(streams))] = {};
    msghdr message = {};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    cmsghdr* header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(sizeof(streams));
    memcpy(CMSG_DATA(header), streams, sizeof(streams));
    return sendmsg(connection, &message, 0) == sizeof(request) &&
           writeAll(connection, strings.data(), strings.size());
}

// Connects the terminal of the app with the one of the root session until that ends. It
// has its own, because Ctrl-C and the like only reach programs of the same session.
bool relay(int terminal, int connection, int32_t* code) {
    sigset_t blocked;
    sigemptyset(&blocked);
    for (int signal : {SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGWINCH}) sigaddset(&blocked, signal);
    sigprocmask(SIG_BLOCK, &blocked, nullptr);
    const int signals = signalfd(-1, &blocked, SFD_CLOEXEC);

    termios before;
    tcgetattr(STDIN_FILENO, &before);
    termios raw = before;
    cfmakeraw(&raw);
    tcsetattr(STDIN_FILENO, TCSADRAIN, &raw);

    // In both directions at once, so that a program that does not read cannot stop its own
    // output
    std::thread([terminal] {
        char data[4096];
        ssize_t n;
        while ((n = TEMP_FAILURE_RETRY(read(STDIN_FILENO, data, sizeof(data)))) > 0) {
            if (!writeAll(terminal, data, n)) return;
        }
        kill(getpid(), SIGHUP);
    }).detach();

    bool answered = true, ended = false;
    pollfd fds[] = {{terminal, POLLIN, 0}, {connection, POLLIN, 0}, {signals, POLLIN, 0}};
    while (true) {
        // The last output can arrive a moment after the end
        const int n = poll(fds, 3, ended ? 100 : -1);
        if (n < 0) continue;
        if (n == 0) break;
        if (fds[0].revents != 0) {
            char data[4096];
            const ssize_t size = TEMP_FAILURE_RETRY(read(terminal, data, sizeof(data)));
            if (size > 0) {
                writeAll(STDOUT_FILENO, data, size);
            } else {
                fds[0].fd = -1;
            }
        }
        if (fds[1].revents != 0) {
            answered = readAll(connection, code, sizeof(*code));
            ended = true;
            fds[1].fd = -1;
        }
        if (fds[2].revents != 0) {
            signalfd_siginfo info;
            if (!readAll(signals, &info, sizeof(info))) break;
            if (info.ssi_signo != SIGWINCH) {
                *code = 128 + info.ssi_signo;
                break;
            }
            winsize size;
            if (ioctl(STDIN_FILENO, TIOCGWINSZ, &size) == 0) ioctl(terminal, TIOCSWINSZ, &size);
        }
    }
    tcsetattr(STDIN_FILENO, TCSADRAIN, &before);
    return answered;
}

int su(int argc, char** argv) {
    // Streams that the app has closed would get mixed up with other files
    int fd;
    while ((fd = open(_PATH_DEVNULL, O_RDWR)) >= 0 && fd <= STDERR_FILENO) {}
    close(fd);

    std::string user = "root", shell = kShell, command;
    std::vector<std::string> program;
    bool hasUser = false, hasCommand = false, login = false, keep = false, once = false;
    pid_t view = 0;

    const option options[] = {
            {"command", required_argument, nullptr, 'c'},
            {"help", no_argument, nullptr, 'h'},
            {"login", no_argument, nullptr, 'l'},
            {"mount-master", no_argument, nullptr, 'M'},
            {"preserve-environment", no_argument, nullptr, 'p'},
            {"shell", required_argument, nullptr, 's'},
            {"target", required_argument, nullptr, 't'},
            {"version", no_argument, nullptr, 'v'},
            {},
    };
    const auto addArgument = [&](int i) {
        if (strcmp(argv[i], "-") == 0) {
            login = true;
        } else if (!hasUser) {
            user = argv[i];
            hasUser = true;
        } else {
            program.assign(argv + i, argv + argc);
            optind = argc;
        }
    };
    // "-" makes everything that is no option appear as an option with the number 1
    int found;
    while ((found = getopt_long(argc, argv, "-c:hlmMps:t:vV", options, nullptr)) != -1) {
        switch (found) {
            case 1:
                addArgument(optind - 1);
                break;
            case 'c':
                // Everything that follows belongs to it, as in Magisk
                command = optarg;
                while (optind < argc) command += std::string(" ") + argv[optind++];
                hasCommand = true;
                break;
            case 'h':
                return usage(0);
            case 'l':
                login = true;
                break;
            case 'M':
                view = 1;
                break;
            case 'm':
                // Twice is the short form of --mount-master
                if (once) view = 1;
                once = !once;
                break;
            case 'p':
                keep = true;
                break;
            case 's':
                shell = optarg;
                break;
            case 't':
                // Magisk's number for what Android itself sees is 0
                view = atoi(optarg) > 0 ? atoi(optarg) : 1;
                break;
            case 'v':
                puts(kVersion);
                return 0;
            case 'V':
                printf("%d\n", atoi(kVersion));
                return 0;
            default:
                return usage(2);
        }
    }
    // What follows after "--"
    while (optind < argc) addArgument(optind++);

    const bool number = user.find_first_not_of("0123456789") == std::string::npos;
    const passwd* account = number ? getpwuid(strtoul(user.c_str(), nullptr, 10))
                                   : getpwnam(user.c_str());
    if (account == nullptr && !number) {
        fprintf(stderr, "su: unknown user %s\n", user.c_str());
        return 1;
    }

    // The path of the program, then its arguments, which start with its name
    if (program.empty()) {
        const std::string name = shell.substr(shell.rfind('/') + 1);
        program = {shell, login ? "-" + name : name};
        if (hasCommand) program.insert(program.end(), {"-c", command});
    } else {
        program.insert(program.begin(), std::string(program[0]));
    }

    if (login) {
        const char* terminal = getenv("TERM");
        const std::string type = terminal != nullptr ? terminal : "";
        clearenv();
        if (!type.empty()) setenv("TERM", type.c_str(), 1);
    }
    if (!keep && !once) {
        setenv("HOME", account != nullptr ? account->pw_dir : "/", 1);
        setenv("SHELL", shell.c_str(), 1);
        setenv("USER", account != nullptr ? account->pw_name : user.c_str(), 1);
        setenv("LOGNAME", account != nullptr ? account->pw_name : user.c_str(), 1);
    }

    char folder[PATH_MAX];
    std::string strings = getcwd(folder, sizeof(folder)) != nullptr ? folder : "/";
    strings += '\0';
    for (const std::string& string : program) strings += string + '\0';
    for (char** variable = environ; *variable != nullptr; variable++) {
        // Libraries of the app do not belong into programs that run as root
        if (strncmp(*variable, "LD_", 3) != 0) strings += std::string(*variable) + '\0';
    }

    const sockaddr_un address = socketAddress();
    const int connection = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (connection < 0 ||
        connect(connection, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
        fail("root is not available");
    }

    int streams[] = {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO};
    int terminal = -1, inner = -1;
    if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) {
        winsize size = {};
        ioctl(STDIN_FILENO, TIOCGWINSZ, &size);
        if (openpty(&terminal, &inner, nullptr, nullptr, &size) != 0) fail("no terminal");
        for (int& stream : streams) {
            if (isatty(stream)) stream = inner;
        }
    }

    const Request request = {
            .size = static_cast<uint32_t>(strings.size()),
            .arguments = static_cast<uint32_t>(program.size() - 1),
            .uid = account != nullptr ? account->pw_uid
                                      : static_cast<uid_t>(strtoul(user.c_str(), nullptr, 10)),
            .view = view,
            .login = login,
            .terminal = terminal >= 0,
    };
    signal(SIGPIPE, SIG_IGN);
    if (!sendRequest(connection, request, strings, streams)) fail("root was refused");
    signal(SIGPIPE, SIG_DFL);

    if (terminal >= 0) close(inner);
    int32_t code;
    if (!(terminal >= 0 ? relay(terminal, connection, &code)
                        : readAll(connection, &code, sizeof(code)))) {
        fprintf(stderr, "su: root was refused\n");
        return 1;
    }
    return code;
}

// ---- The root process ----

void label(const char* path, const std::string& type) {
    const std::string context = "u:object_r:" + type + ":s0";
    if (setxattr(path, "security.selinux", context.c_str(), context.size() + 1, 0) != 0) {
        LOG("No label for %s: %s", path, strerror(errno));
    }
}

bool receiveRequest(int connection, Request* request, int (&streams)[3]) {
    iovec data = {request, sizeof(*request)};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(streams))] = {};
    msghdr message = {};
    message.msg_iov = &data;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof(control);
    if (TEMP_FAILURE_RETRY(recvmsg(connection, &message, MSG_CMSG_CLOEXEC)) != sizeof(*request)) {
        return false;
    }
    cmsghdr* header = CMSG_FIRSTHDR(&message);
    if (header == nullptr || header->cmsg_type != SCM_RIGHTS ||
        header->cmsg_len != CMSG_LEN(sizeof(streams))) {
        return false;
    }
    memcpy(streams, CMSG_DATA(header), sizeof(streams));
    return true;
}

[[noreturn]] void run(const Request& request, std::vector<char*>& strings, pid_t app,
                      const int (&streams)[3]) {
    setsid();
    for (int i = 0; i < 3; i++) dup2(streams[i], i);
    if (request.terminal != 0) {
        ioctl(STDIN_FILENO, TIOCSCTTY, 0);
        // Many commands hand their terminal over to a service of Android. All services
        // use terminals of this type, for example that of adb, but not those of apps.
        label("/proc/self/fd/0", "devpts");
    }
    const pid_t process = request.view > 0 ? request.view : app;
    const int view =
            open(("/proc/" + std::to_string(process) + "/ns/mnt").c_str(), O_RDONLY | O_CLOEXEC);
    if (view < 0 || setns(view, CLONE_NEWNS) != 0) {
        dprintf(STDERR_FILENO, "su: no view of the file system: %s\n", strerror(errno));
        _exit(126);
    }

    // The programs of init are the last that the kernel ends when memory runs out. This
    // is no such program.
    const int score = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
    if (score >= 0) writeAll(score, "0", 1);
    umask(022);
    if (setgroups(0, nullptr) != 0 || setresgid(request.uid, request.uid, request.uid) != 0 ||
        setresuid(request.uid, request.uid, request.uid) != 0) {
        dprintf(STDERR_FILENO, "su: cannot become the user: %s\n", strerror(errno));
        _exit(126);
    }
    if (chdir(strings[0]) != 0 && chdir("/") != 0) _exit(126);

    std::vector<char*> arguments(strings.begin() + 2, strings.begin() + 2 + request.arguments);
    arguments.push_back(nullptr);
    if (request.login != 0) {
        unsetenv(kControl);
    } else {
        clearenv();
    }
    for (size_t i = 2 + request.arguments; i < strings.size(); i++) putenv(strings[i]);
    execvp(strings[1], arguments.data());
    const int error = errno;
    dprintf(STDERR_FILENO, "su: %s: %s\n", strings[1], strerror(error));
    _exit(error == ENOENT ? 127 : 126);
}

// One call of "su"
void session(int connection, const std::map<uid_t, std::string>& apps) {
    ucred peer;
    socklen_t length = sizeof(peer);
    if (getsockopt(connection, SOL_SOCKET, SO_PEERCRED, &peer, &length) != 0) return;
    // Programs that already are root can use it, too
    const auto app = apps.find(peer.uid);
    if (peer.uid != 0 && app == apps.end()) {
        LOG("Refused root to user %d", peer.uid);
        return;
    }

    Request request;
    int streams[3];
    if (!receiveRequest(connection, &request, streams) || request.size == 0 ||
        request.size > kMaxSize) {
        return;
    }
    std::string data(request.size, '\0');
    if (!readAll(connection, data.data(), data.size()) || data.back() != '\0') return;
    std::vector<char*> strings;
    for (size_t i = 0; i < data.size(); i += strlen(&data[i]) + 1) strings.push_back(&data[i]);
    if (request.arguments == 0 || strings.size() < 2 ||
        strings.size() - 2 < request.arguments) {
        return;
    }
    LOG("%s uses root", app != apps.end() ? app->second.c_str() : "A program of root");

    signal(SIGCHLD, SIG_DFL);
    const pid_t child = fork();
    if (child == 0) run(request, strings, peer.pid, streams);
    for (int stream : streams) close(stream);
    if (child < 0) return;

    // Until the program ends. When the app ends "su" before that, the program has to know.
    const int process = syscall(SYS_pidfd_open, child, 0);
    pollfd fds[] = {{process, POLLIN, 0}, {connection, 0, 0}};
    if (process >= 0 && TEMP_FAILURE_RETRY(poll(fds, 2, -1)) > 0 && fds[0].revents == 0) {
        kill(child, SIGHUP);
    }

    int status;
    if (TEMP_FAILURE_RETRY(waitpid(child, &status, 0)) != child) return;
    const int32_t code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    send(connection, &code, sizeof(code), MSG_NOSIGNAL);
}

long number(const std::string& status, const std::string& name) {
    const size_t i = status.find("\n" + name + ":");
    return i == std::string::npos ? -1 : strtol(&status[i + name.size() + 2], nullptr, 10);
}

// Gives the folder with "su" to an app that has just started
void show(pid_t pid, uid_t uid, const char* name) {
    const int folder =
            syscall(SYS_open_tree, AT_FDCWD, kFolder, OPEN_TREE_CLONE | OPEN_TREE_CLOEXEC);
    const int process =
            open(("/proc/" + std::to_string(pid)).c_str(), O_DIRECTORY | O_CLOEXEC);

    // A new process still has the user and the view of the file system of the zygote, which
    // all apps come from. It gets its own view first and its own user later.
    std::string status;
    for (int i = 0; number(status, "Uid") != static_cast<long>(uid); i++) {
        if (i > 0) usleep(1000);
        char data[4096];
        const int file = openat(process, "status", O_RDONLY | O_CLOEXEC);
        const ssize_t size = file < 0 ? -1 : TEMP_FAILURE_RETRY(read(file, data, sizeof(data)));
        close(file);
        if (size <= 0 || i == 10000) return;
        status.assign(data, size);
    }

    // In the view of the zygote, all apps would find "su"
    const std::string zygote = "/proc/" + std::to_string(number(status, "PPid")) + "/ns/mnt";
    struct stat own, other;
    if (fstatat(process, "ns/mnt", &own, 0) != 0 || stat(zygote.c_str(), &other) != 0 ||
        own.st_ino == other.st_ino) {
        LOG("%s has no view of the file system of its own", name);
        return;
    }

    const int view = openat(process, "ns/mnt", O_RDONLY | O_CLOEXEC);
    if (setns(view, CLONE_NEWNS) != 0 ||
        syscall(SYS_move_mount, folder, "", AT_FDCWD, kFolder, MOVE_MOUNT_F_EMPTY_PATH) != 0) {
        LOG("%s does not get su: %s", name, strerror(errno));
        return;
    }
    LOG("%s has su, process %d", name, pid);
}

// Makes the folder with "su" and its socket, which only this process sees at first
int makeFolder() {
    const int program = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    struct stat info;
    umask(0);
    // A slave, so that nothing stays mounted here that Android unmounts
    if (program < 0 || fstat(program, &info) != 0 || unshare(CLONE_NEWNS) != 0 ||
        mount(nullptr, "/", nullptr, MS_REC | MS_SLAVE, nullptr) != 0 ||
        mount("tmpfs", kFolder, "tmpfs", MS_NOSUID | MS_NODEV, "mode=0755") != 0) {
        return -1;
    }

    const int copy = open(kSu, O_WRONLY | O_CREAT | O_CLOEXEC, 0755);
    for (off_t left = info.st_size; left > 0;) {
        const ssize_t n = sendfile(copy, program, nullptr, left);
        if (n <= 0) return -1;
        left -= n;
    }
    close(copy);
    close(program);

    const sockaddr_un address = socketAddress();
    const int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listener < 0 ||
        bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
        chmod(kSocket, 0666) != 0 || listen(listener, SOMAXCONN) != 0) {
        return -1;
    }

    label(kSu, "system_file");
    label(kSocket, "extra_root_socket");
    label(kFolder, "system_file");
    if (mount(nullptr, kFolder, nullptr,
              MS_REMOUNT | MS_BIND | MS_RDONLY | MS_NOSUID | MS_NODEV, nullptr) != 0) {
        return -1;
    }
    return listener;
}

// Only returns when it cannot work at all
void serve() {
    const char* number = getenv(kControl);
    const int control = number != nullptr ? atoi(number) : -1;
    if (control < 0 || fcntl(control, F_SETFD, FD_CLOEXEC) != 0 || listen(control, 1) != 0) {
        LOG("No socket for Android's system process");
        return;
    }
    const int listener = makeFolder();
    if (listener < 0) {
        LOG("No folder for su: %s", strerror(errno));
        return;
    }
    signal(SIGCHLD, SIG_IGN);

    std::map<uid_t, std::string> apps;
    int system = -1;
    while (true) {
        pollfd fds[] = {{listener, POLLIN, 0}, {control, POLLIN, 0}, {system, POLLIN, 0}};
        if (poll(fds, 3, -1) < 0) continue;
        for (int i : {0, 1}) {
            if (fds[i].revents == 0) continue;
            const int connection = accept4(fds[i].fd, nullptr, nullptr, SOCK_CLOEXEC);
            if (connection < 0) {
                LOG("No connection: %s", strerror(errno));
                sleep(1);
                continue;
            }
            ucred peer;
            socklen_t length = sizeof(peer);
            if (i == 0) {
                if (fork() == 0) {
                    close(system);
                    session(connection, apps);
                    _exit(0);
                }
            } else if (getsockopt(connection, SOL_SOCKET, SO_PEERCRED, &peer, &length) == 0 &&
                       peer.uid == kSystem) {
                // Android's system process has started, maybe not for the first time
                close(system);
                system = connection;
                continue;
            }
            close(connection);
        }
        if (fds[2].revents != 0 && fds[2].fd == system) {
            // "<process> <user> <name>", when an app has started
            char message[512] = {}, name[256];
            int pid, uid;
            const ssize_t size =
                    TEMP_FAILURE_RETRY(read(system, message, sizeof(message) - 1));
            if (size <= 0) {
                close(system);
                system = -1;
            } else if (sscanf(message, "%d %d %255s", &pid, &uid, name) == 3) {
                apps[uid] = name;
                if (fork() == 0) {
                    show(pid, uid, name);
                    _exit(0);
                }
            }
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2 || strcmp(argv[1], "--daemon") != 0 || getuid() != 0) return su(argc, argv);

    serve();
    // If it ended now, init would start it again and again
    while (true) pause();
}
