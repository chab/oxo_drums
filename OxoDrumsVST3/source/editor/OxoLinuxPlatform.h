#pragma once

#if defined(__linux__)

#include <atomic>
#include <cctype>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <spawn.h>
#include <string>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

extern char **environ;

namespace oxo::lx {

inline bool OnPath(const char *tool) {
    const char *path = std::getenv("PATH");
    std::string dirs = path ? path : "/usr/bin:/bin";
    std::size_t start = 0;
    while (start <= dirs.size()) {
        const std::size_t end = dirs.find(':', start);
        const std::string dir = dirs.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!dir.empty() && ::access((dir + "/" + tool).c_str(), X_OK) == 0) return true;
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return false;
}

inline int PidFd(pid_t pid) {
#ifdef SYS_pidfd_open
    return int(::syscall(SYS_pidfd_open, pid, 0));
#else
    (void)pid;
    return -1;
#endif
}

inline void SignalPidFd(int pidfd, int sig) {
#ifdef SYS_pidfd_send_signal
    if (pidfd >= 0) ::syscall(SYS_pidfd_send_signal, pidfd, sig, nullptr, 0);
#else
    (void)pidfd;
    (void)sig;
#endif
}

inline bool Spawn(const std::vector<std::string> &argv, pid_t &pid, int &fd) {
    int fds[2];
    if (argv.empty() || ::pipe2(fds, O_CLOEXEC) != 0) return false;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, fds[1], 1);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    std::vector<char *> args;
    args.reserve(argv.size() + 1);
    for (const auto &a : argv) args.push_back(const_cast<char *>(a.c_str()));
    args.push_back(nullptr);
    pid = -1;
    const int spawned = ::posix_spawnp(&pid, args[0], &actions, nullptr, args.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(fds[1]);
    if (spawned != 0) {
        ::close(fds[0]);
        return false;
    }
    fd = fds[0];
    return true;
}

inline int Run(const std::vector<std::string> &argv, std::string *out,
               const std::function<void(int)> &owned = {}) {
    pid_t pid = -1;
    int fd = -1;
    if (!Spawn(argv, pid, fd)) return -1;
    const int pidfd = owned ? PidFd(pid) : -1;
    if (owned) owned(pidfd);
    std::string data;
    char buffer[4096];
    for (;;) {
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));
        if (n > 0) data.append(buffer, std::size_t(n));
        else if (n == 0 || errno != EINTR) break;
    }
    ::close(fd);
    if (owned) owned(-1);
    if (pidfd >= 0) ::close(pidfd);
    int status = 0;
    pid_t w;
    do w = ::waitpid(pid, &status, 0); while (w < 0 && errno == EINTR);
    if (out) *out = data;
    if (w < 0) return data.empty() ? 1 : 0;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

class Child {
public:
    Child() = default;
    Child(const Child &) = delete;
    Child &operator=(const Child &) = delete;
    ~Child() { Stop(); }

    bool Start(const std::vector<std::string> &argv) {
        if (!Spawn(argv, pid_, fd_)) return false;
        ::fcntl(fd_, F_SETFL, ::fcntl(fd_, F_GETFL) | O_NONBLOCK);
        pidfd_ = PidFd(pid_);
        return true;
    }

    bool Poll() {
        if (pid_ <= 0) return true;
        char buffer[4096];
        while (fd_ >= 0) {
            const ssize_t n = ::read(fd_, buffer, sizeof(buffer));
            if (n > 0) {
                out_.append(buffer, std::size_t(n));
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && errno == EAGAIN) return false;
            ::close(fd_);
            fd_ = -1;
        }
        int status = 0;
        const pid_t w = ::waitpid(pid_, &status, WNOHANG);
        if (w == 0) return false;
        status_ = w < 0 ? (out_.empty() ? 1 : 0) : WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        Forget();
        return true;
    }

    int Status() const { return status_; }
    const std::string &Output() const { return out_; }

private:
    void Stop() {
        if (pid_ <= 0) return;
        if (pidfd_ >= 0) SignalPidFd(pidfd_, SIGTERM);
        else if (fd_ >= 0) ::kill(pid_, SIGTERM);
        int status = 0;
        pid_t w = 0;
        for (int i = 0; i < 50 && w == 0; ++i) {
            while ((w = ::waitpid(pid_, &status, WNOHANG)) < 0 && errno == EINTR) {}
            if (w == 0) ::usleep(10000);
        }
        if (w == 0) {
            if (pidfd_ >= 0) SignalPidFd(pidfd_, SIGKILL);
            else ::kill(pid_, SIGKILL);
            while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {}
        }
        Forget();
    }

    void Forget() {
        if (fd_ >= 0) ::close(fd_);
        if (pidfd_ >= 0) ::close(pidfd_);
        fd_ = pidfd_ = -1;
        pid_ = -1;
    }

    pid_t pid_ = -1;
    int fd_ = -1;
    int pidfd_ = -1;
    int status_ = -1;
    std::string out_;
};

inline void Detach(const std::vector<std::string> &argv) {
    if (argv.empty()) return;
    std::vector<std::string> shell{"sh", "-c", "\"$0\" \"$@\" </dev/null >/dev/null 2>&1 &"};
    shell.insert(shell.end(), argv.begin(), argv.end());
    std::vector<char *> args;
    args.reserve(shell.size() + 1);
    for (const auto &a : shell) args.push_back(const_cast<char *>(a.c_str()));
    args.push_back(nullptr);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
#ifdef POSIX_SPAWN_SETSID
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
#endif
    pid_t pid = -1;
    if (::posix_spawnp(&pid, "sh", nullptr, &attr, args.data(), environ) == 0) {
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    }
    posix_spawnattr_destroy(&attr);
}

inline void OpenExternal(const std::string &target) {
    if (!target.empty()) Detach({"xdg-open", target});
}

inline std::string PercentEncodePath(const std::string &s) {
    static const char *hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~') out += char(c);
        else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

inline std::string FileUri(const std::string &path) {
    return "file://" + PercentEncodePath(path);
}

inline void Reveal(const std::string &path) {
    if (path.empty()) return;
    std::string ignored;
    const int r = Run({"dbus-send", "--session", "--print-reply", "--dest=org.freedesktop.FileManager1",
                       "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1.ShowItems",
                       "array:string:" + FileUri(path), "string:"},
                      &ignored);
    if (r == 0) return;
    std::string folder = path;
    struct stat st{};
    if (::stat(path.c_str(), &st) == 0 && !S_ISDIR(st.st_mode)) {
        const std::size_t slash = folder.find_last_of('/');
        if (slash != std::string::npos) folder = folder.substr(0, slash ? slash : 1);
    }
    OpenExternal(folder);
}

// ---- Freedesktop Trash ($XDG_DATA_HOME/Trash) ------------------------------

inline std::filesystem::path TrashRoot() {
    if (const char *x = std::getenv("XDG_DATA_HOME"); x && *x) return std::filesystem::path(x) / "Trash";
    if (const char *h = std::getenv("HOME"); h && *h) return std::filesystem::path(h) / ".local/share/Trash";
    return {};
}

inline dev_t DeviceOf(std::filesystem::path p) {
    struct stat st{};
    while (!p.empty()) {
        if (::stat(p.c_str(), &st) == 0) return st.st_dev;
        if (p == p.parent_path()) break;
        p = p.parent_path();
    }
    return dev_t(-1);
}

inline bool MoveToTrash(const std::filesystem::path &path) {
    namespace fs = std::filesystem;
    if (path.empty() || !path.is_absolute()) return false;
    const fs::path trash = TrashRoot();
    if (trash.empty()) return false;
    const dev_t device = DeviceOf(path);
    if (device == dev_t(-1) || device != DeviceOf(trash)) return false;

    std::error_code ec;
    const fs::path files = trash / "files";
    const fs::path info = trash / "info";
    fs::create_directories(files, ec);
    fs::create_directories(info, ec);
    if (ec) return false;

    const std::string base = path.filename().string();
    std::string name = base;
    for (int n = 2; fs::exists(files / name) || fs::exists(info / (name + ".trashinfo")); ++n) {
        name = base + "." + std::to_string(n);
    }

    char date[32];
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%S", &tm);
    {
        std::ofstream f(info / (name + ".trashinfo"), std::ios::trunc);
        if (!f) return false;
        f << "[Trash Info]\nPath=" << PercentEncodePath(path.string()) << "\nDeletionDate=" << date << "\n";
        if (!f) return false;
    }
    fs::rename(path, files / name, ec);
    if (ec) {
        fs::remove(info / (name + ".trashinfo"), ec);
        return false;
    }
    return true;
}

// ---- Non-blocking file/folder dialogs (zenity, else kdialog) ---------------

class Dialogs {
public:
    enum class Tool { Missing, Zenity, KDialog };
    struct Filter {
        std::string label;
        std::string ext; // without dot, e.g. "oxd"
    };
    using Then = std::function<void(const std::string &)>;

    static Tool Which() {
        static const Tool tool = OnPath("zenity") ? Tool::Zenity : OnPath("kdialog") ? Tool::KDialog : Tool::Missing;
        return tool;
    }

    void OpenFile(const std::string &title, const std::string &initialDir,
                  const std::vector<Filter> &filters, Then then) {
        const std::string startDir = DirArg(initialDir);
        if (Which() == Tool::Zenity) {
            std::vector<std::string> argv{"zenity", "--file-selection", "--title=" + title};
            if (!startDir.empty()) argv.push_back("--filename=" + startDir);
            AppendZenityFilters(argv, filters);
            Start(std::move(argv), PathThen(std::move(then)));
        } else if (Which() == Tool::KDialog) {
            std::vector<std::string> argv{"kdialog", "--title", title, "--getopenfilename",
                                          startDir.empty() ? Home() : startDir};
            const std::string kfilter = KDialogFilter(filters);
            if (!kfilter.empty()) argv.push_back(kfilter);
            Start(std::move(argv), PathThen(std::move(then)));
        } else {
            NoTool();
        }
    }

    void SaveFile(const std::string &title, const std::string &initialDir, const std::string &defaultName,
                  const std::vector<Filter> &filters, Then then) {
        const std::string defaultExt = filters.empty() ? std::string() : filters.front().ext;
        Then withExt = [defaultExt, then = std::move(then)](const std::string &chosen) {
            std::string path = chosen;
            const std::size_t slash = path.find_last_of('/');
            const std::size_t dot = path.find_last_of('.');
            if (!defaultExt.empty() && (dot == std::string::npos || (slash != std::string::npos && dot < slash))) {
                path += "." + defaultExt;
            }
            if (then) then(path);
        };
        std::string seed = DirArg(initialDir);
        if (!defaultName.empty()) {
            seed = (seed.empty() ? Home() : seed) + defaultName;
        }
        if (Which() == Tool::Zenity) {
            std::vector<std::string> argv{"zenity", "--file-selection", "--save", "--confirm-overwrite",
                                          "--title=" + title};
            if (!seed.empty()) argv.push_back("--filename=" + seed);
            AppendZenityFilters(argv, filters);
            Start(std::move(argv), PathThen(std::move(withExt)));
        } else if (Which() == Tool::KDialog) {
            std::vector<std::string> argv{"kdialog", "--title", title, "--getsavefilename",
                                          seed.empty() ? Home() : seed};
            const std::string kfilter = KDialogFilter(filters);
            if (!kfilter.empty()) argv.push_back(kfilter);
            Start(std::move(argv), PathThen(std::move(withExt)));
        } else {
            NoTool();
        }
    }

    void PickFolder(const std::string &title, const std::string &initialDir, Then then) {
        const std::string startDir = DirArg(initialDir);
        if (Which() == Tool::Zenity) {
            std::vector<std::string> argv{"zenity", "--file-selection", "--directory", "--title=" + title};
            if (!startDir.empty()) argv.push_back("--filename=" + startDir);
            Start(std::move(argv), PathThen(std::move(then)));
        } else if (Which() == Tool::KDialog) {
            Start({"kdialog", "--title", title, "--getexistingdirectory",
                   startDir.empty() ? Home() : startDir},
                  PathThen(std::move(then)));
        } else {
            NoTool();
        }
    }

    std::function<void(const std::string &)> fallback;

    bool Busy() const { return child_ || !queue_.empty(); }

    void Poll() {
        if (!child_ || !child_->Poll()) return;
        const int status = child_->Status();
        const std::string out = child_->Output();
        Done done = std::move(done_);
        done_ = nullptr;
        child_.reset();
        if (done) done(status, out);
        Next();
    }

    void Close() {
        if (!child_) return;
        Done done = std::move(done_);
        done_ = nullptr;
        child_.reset();
        if (done) done(1, {});
        Next();
    }

    void Cancel() {
        queue_.clear();
        done_ = nullptr;
        child_.reset();
    }

private:
    using Done = std::function<void(int status, const std::string &out)>;
    struct Job {
        std::vector<std::string> argv;
        Done done;
    };

    void Start(std::vector<std::string> argv, Done done) {
        queue_.push_back({std::move(argv), std::move(done)});
        Next();
    }

    void Next() {
        while (!child_ && !queue_.empty()) {
            Job job = std::move(queue_.front());
            queue_.pop_front();
            auto child = std::make_unique<Child>();
            if (child->Start(job.argv)) {
                child_ = std::move(child);
                done_ = std::move(job.done);
            } else if (job.done) {
                job.done(-1, {});
            }
        }
    }

    static std::string DirArg(const std::string &dir) {
        if (dir.empty()) return {};
        return dir.back() == '/' ? dir : dir + "/";
    }

    static void AppendZenityFilters(std::vector<std::string> &argv, const std::vector<Filter> &filters) {
        if (!filters.empty()) {
            if (filters.size() == 1) {
                argv.push_back("--file-filter=" + filters[0].label + " | *." + filters[0].ext);
            } else {
                std::string allPatterns;
                for (std::size_t i = 0; i < filters.size(); ++i) {
                    if (i > 0) allPatterns += ' ';
                    allPatterns += "*." + filters[i].ext;
                }
                argv.push_back("--file-filter=Supported files | " + allPatterns);
                for (const Filter &f : filters) {
                    argv.push_back("--file-filter=" + f.label + " | *." + f.ext);
                }
            }
        }
        argv.push_back("--file-filter=All files | *");
    }

    static std::string KDialogFilter(const std::vector<Filter> &filters) {
        if (filters.empty()) return {};
        std::string allPatterns;
        for (std::size_t i = 0; i < filters.size(); ++i) {
            if (i > 0) allPatterns += ' ';
            allPatterns += "*." + filters[i].ext;
        }
        const std::string label = filters.size() == 1 ? filters[0].label : std::string("Supported files");
        return allPatterns + "|" + label;
    }

    static Done PathThen(Then then) {
        return [then = std::move(then)](int r, const std::string &out) {
            std::string s = out;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            if (r == 0 && !s.empty() && then) then(s);
        };
    }

    void NoTool() {
        if (fallback) fallback("Install zenity (or kdialog on KDE) for file dialogs.");
    }

    static std::string Home() {
        const char *h = std::getenv("HOME");
        return h && *h ? std::string(h) + "/" : "/";
    }

    std::deque<Job> queue_;
    std::unique_ptr<Child> child_;
    Done done_;
};

// ---- Background HTTP GET (curl) --------------------------------------------

class HttpGet {
public:
    HttpGet() = default;
    HttpGet(const HttpGet &) = delete;
    HttpGet &operator=(const HttpGet &) = delete;
    ~HttpGet() { Cancel(); }

    bool Start(const std::string &url) {
        if (Running()) return false;
        Cancel();
        done_ = false;
        body_.reset();
        thread_ = std::thread([this, url] {
            std::string out;
            const int r = Run({"curl", "-fsSL", "--connect-timeout", "10", "--max-time", "20", url}, &out,
                              [this](int pidfd) {
                                  std::lock_guard<std::mutex> lock(mutex_);
                                  pidfd_ = pidfd;
                              });
            std::lock_guard<std::mutex> lock(mutex_);
            if (r == 0 && !out.empty() && out.size() <= (1u << 20)) body_ = std::move(out);
            done_ = true;
        });
        return true;
    }

    bool Running() const { return thread_.joinable() && !done_; }
    bool Done() const { return thread_.joinable() && done_; }

    std::optional<std::string> Take() {
        if (thread_.joinable()) thread_.join();
        std::lock_guard<std::mutex> lock(mutex_);
        auto b = std::move(body_);
        body_.reset();
        return b;
    }

    void Cancel() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            SignalPidFd(pidfd_, SIGTERM);
        }
        if (thread_.joinable()) thread_.join();
        done_ = false;
    }

private:
    std::thread thread_;
    std::mutex mutex_;
    std::optional<std::string> body_;
    std::atomic<bool> done_{false};
    int pidfd_ = -1;
};

} // namespace oxo::lx

#endif
