// Linux: the recompiled code, <exe>.so beside the executable, built on the player's PC from their copy of the game
// as game_code.cpp does on Windows. xbe_recomp (in the compiler folder) translates the xbe to C++, the system's
// clang++ compiles it, and the objects are linked into a shared object the executable loads. A small SDL window
// shows the progress; --prepare prints it instead.
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>
#include <toml++/toml.hpp>

#include "app/app.h"
#include "core/log.h"
#include "image_symbols.h"
#include "kernel/disc.h"
#include "kernel/kernel.h"
#include "xbe/xbe.h"

extern const char kImageSha1[];  // the xbe the build recompiled into this executable, written by CMake

namespace dispatch {
bool Load(const std::filesystem::path& dll);  // cpu/dispatch.cpp
}

namespace app {

namespace {

namespace fs = std::filesystem;

// an executable and the xbe recompiled into it, from GameInfo::images, with the config that names that xbe
struct Image {
    std::string exe;
    std::string xbe;
    fs::path config;
};

// as CMake compiles the code for a development build. The code includes only the few headers in the compiler folder,
// so the compiler alone is enough: no C or C++ library headers need to be installed.
const char* const kCompileFlags[] = {"-std=c++20", "-O2", "-march=x86-64-v2", "-fno-strict-aliasing", "-fPIC",
                                     "-DNDEBUG",   "-DX86_GAME_CODE", "-nostdinc", "-nostdinc++", "-w"};
constexpr uint64_t kJobMemory = 512ull << 20;  // a compiler's peak on the biggest file is about half of this
constexpr uint64_t kDiskNeeded = 1ull << 30;

enum class Stage { Translating, Compiling, Linking, Ready };

struct Progress {
    std::atomic<Stage> stage{Stage::Translating};
    std::atomic<uint64_t> bytes_done{0};
    std::atomic<uint64_t> bytes_total{0};
    std::atomic<uint32_t> files_done{0};
    std::atomic<uint32_t> files_total{0};
    std::atomic<uint32_t> first_wave{1};  // files compiled before the time left is worth showing
    std::atomic<int64_t> compile_start{0};
    std::atomic<bool> cancel{false};
};

Progress g_progress;
std::string g_failure;  // the step that failed, written by the build thread before it ends

int64_t NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

fs::path CompilerDir() { return ExeDir() / "compiler"; }

bool RecordFailure(const std::string& what) {
    g_failure = what;
    LOGE("Game code: %s", what.c_str());
    return false;
}

uint32_t EntryOf(const std::vector<uint8_t>& xbe) {
    xbe::Image image;
    std::string error;
    return image.Parse(xbe, error) ? image.entry : 0;
}

// the config in compiler/config whose [xbe] path is this xbe; releases of one xbe are told apart by the entry point
fs::path ConfigFor(const std::string& xbe, const std::vector<uint8_t>& data = {}) {
    uint32_t entry = data.empty() ? 0 : EntryOf(data);
    fs::path first;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(CompilerDir() / "config", ec)) {
        try {
            toml::table t = toml::parse_file(e.path().string());
            std::string path = t["xbe"]["path"].value_or(std::string());
            std::replace(path.begin(), path.end(), '\\', '/');
            if (fs::path(path).filename() != xbe) continue;
            if (entry && t["xbe"]["entry"].value_or(int64_t(0)) == entry) return e.path();
            if (first.empty()) first = e.path();
        } catch (const toml::parse_error&) {
        }
    }
    return first;
}

std::vector<Image> Images() {
    std::vector<Image> images;
    for (auto& [xbe, exe] : kGame.images) images.push_back({exe, xbe, ConfigFor(xbe)});
    return images;
}

fs::path WorkDir(const Image& image) { return CompilerDir() / "work" / image.exe; }
fs::path CodeLib(const Image& image) { return ExeDir() / (image.exe + ".so"); }
fs::path StampFile(const Image& image) { return ExeDir() / (image.exe + "_built.txt"); }
fs::path CompileLog() { return DataDir() / "logs" / "compile.log"; }

uint32_t PartitionCount(const Image& image) {
    try {
        toml::table t = toml::parse_file(image.config.string());
        return uint32_t(t["xbe"]["partitions"].value_or(int64_t(0)));
    } catch (const toml::parse_error&) {
        return 0;
    }
}

// the first of the names that is a program on the PATH, as its full path; empty when none is
std::string FindProgram(const std::vector<std::string>& names) {
    std::string path = std::getenv("PATH") ? std::getenv("PATH") : "/usr/local/bin:/usr/bin:/bin";
    for (const std::string& name : names) {
        size_t at = 0;
        while (at <= path.size()) {
            size_t end = path.find(':', at);
            if (end == std::string::npos) end = path.size();
            fs::path candidate = fs::path(path.substr(at, end - at)) / name;
            if (access(candidate.c_str(), X_OK) == 0) return candidate.string();
            at = end + 1;
        }
    }
    return {};
}

// the system's compiler: XBE_CLANG, else the newest clang++ on the PATH
std::string FindClang() {
    if (const char* named = std::getenv("XBE_CLANG"); named && *named) return named;
    std::vector<std::string> names{"clang++"};
    for (int version = 30; version >= 15; version--) names.push_back("clang++-" + std::to_string(version));
    return FindProgram(names);
}

// the linker clang runs: LLVM's when installed, else the system's
bool HasLld() { return !FindProgram({"ld.lld"}).empty(); }
bool HasLinker() { return HasLld() || !FindProgram({"ld"}).empty(); }

// an image to build, with what its finished code is stamped with
struct Target {
    const Image* image = nullptr;
    std::vector<uint8_t> xbe;
    std::string stamp;
};

// the code serves the executable it was linked for and the xbe it was translated from
bool StampFor(const Image& image, const std::vector<uint8_t>& xbe, std::string& stamp) {
    struct stat st {};
    if (stat((ExeDir() / image.exe).c_str(), &st) != 0) return false;
    stamp = std::to_string(st.st_size) + " " + std::to_string(st.st_mtim.tv_sec) + " " + Sha1(xbe);
    return true;
}

// a development build's code has no stamp: it is current when newer than the executable and the game is the release
// it was built from
bool Current(const Target& target) {
    std::error_code ec;
    fs::file_time_type built = fs::last_write_time(CodeLib(*target.image), ec);
    if (ec) return false;
    std::ifstream f(StampFile(*target.image));
    bool built_release = target.image->xbe != IMAGE_XBE || Sha1(target.xbe) == kImageSha1;
    if (!f) return built_release && built > fs::last_write_time(ExeDir() / target.image->exe, ec);
    std::string line;
    return std::getline(f, line) && line == target.stamp;
}

bool ReadXbe(const GameFiles& game, const char* name, std::vector<uint8_t>& out) {
    if (std::string_view(name) == IMAGE_XBE) {
        out = game.xbe;
        return true;
    }
    std::ifstream f(game.dir / name, std::ios::binary);
    if (f) {
        out.assign(std::istreambuf_iterator<char>(f), {});
        return true;
    }
    const kernel::Disc* disc = kernel::MountedDisc();
    return disc && disc->Load(name, out);
}

std::vector<Target> StaleTargets(const GameFiles& game, std::vector<Image>& images) {
    std::vector<Target> stale;
    for (Image& image : images) {
        Target target{&image};
        if (!ReadXbe(game, image.xbe.c_str(), target.xbe)) {
            LOGR("Game code: no %s in the game files, %s is not built", image.xbe.c_str(), image.exe.c_str());
            continue;
        }
        image.config = ConfigFor(image.xbe, target.xbe);
        if (!StampFor(image, target.xbe, target.stamp) || Current(target)) continue;
        stale.push_back(std::move(target));
    }
    return stale;
}

// starts and waits on the build's processes, their output in logs/compile.log; they end with this process
class Processes {
public:
    Processes() {
        std::error_code ec;
        fs::create_directories(CompileLog().parent_path(), ec);
        log_ = open(CompileLog().c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
    }
    ~Processes() {
        if (log_ >= 0) close(log_);
    }

    // 0 when it did not start
    pid_t Start(const std::vector<std::string>& command, const fs::path& dir) {
        std::string line;
        for (const std::string& part : command) line += part + " ";
        line += "\n";
        if (log_ >= 0) (void)!write(log_, line.data(), line.size());
        pid_t child = fork();
        if (child < 0) return 0;
        if (child == 0) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            if (log_ >= 0) {
                dup2(log_, STDOUT_FILENO);
                dup2(log_, STDERR_FILENO);
            }
            if (chdir(dir.c_str()) != 0) _exit(126);
            (void)!nice(5);
            std::vector<char*> argv;
            for (const std::string& part : command) argv.push_back(const_cast<char*>(part.c_str()));
            argv.push_back(nullptr);
            execvp(argv[0], argv.data());
            _exit(127);
        }
        children_.push_back(child);
        return child;
    }

    // waits for any of the build's processes: its pid and whether it exited cleanly; 0 when cancelled
    pid_t WaitAny(bool& ok) {
        for (;;) {
            int status = 0;
            pid_t done = waitpid(-1, &status, WNOHANG);
            if (done > 0 && std::erase(children_, done)) {
                ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
                return done;
            }
            if (g_progress.cancel) {
                Cancel();
                return 0;
            }
            if (done <= 0) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }

    bool Cancel() {
        for (pid_t child : children_) kill(child, SIGKILL);
        for (pid_t child : children_) waitpid(child, nullptr, 0);
        children_.clear();
        return false;
    }

private:
    int log_ = -1;
    std::vector<pid_t> children_;
};

// xbe_recomp writes each image's C++ into its work folder
bool Translate(std::vector<Target>& targets, Processes& run) {
    for (Target& target : targets) {
        fs::path work = WorkDir(*target.image);
        fs::path xbe = work / target.image->xbe;
        std::ofstream(xbe, std::ios::binary).write(reinterpret_cast<const char*>(target.xbe.data()), target.xbe.size());
        std::vector<std::string> command{(CompilerDir() / "xbe_recomp").string(), target.image->config.string(),
                                         xbe.string(), work.string(), "--xdk", (CompilerDir() / "xdk").string()};
        if (!run.Start(command, work)) return RecordFailure("xbe_recomp could not be started.");
        bool ok = false;
        if (!run.WaitAny(ok)) return false;
        if (!ok) return RecordFailure("Translating " + target.image->xbe + " failed.");
    }
    return true;
}

// a source to compile and the object it makes
struct Job {
    fs::path source;
    fs::path object;
    uint64_t bytes = 0;
};

void AddJobs(const Image& image, std::vector<Job>& jobs) {
    fs::path work = WorkDir(image);
    std::vector<std::string> names{"x86_func_mapping"};
    for (uint32_t i = 0; i < PartitionCount(image); i++) names.push_back("x86_recomp." + std::to_string(i));
    std::error_code ec;
    fs::file_time_type shared = fs::last_write_time(work / "x86_recomp_shared.h", ec);
    for (auto& e : fs::recursive_directory_iterator(CompilerDir() / "include", ec))
        shared = std::max(shared, e.last_write_time(ec));
    for (const std::string& name : names) {
        Job job{work / (name + ".cpp"), work / (name + ".o")};
        job.bytes = fs::file_size(job.source, ec);
        fs::file_time_type built = fs::last_write_time(job.object, ec);
        if (!ec && built > shared && built > fs::last_write_time(job.source, ec)) continue;
        jobs.push_back(std::move(job));
    }
}

// compilers that run at once: one a logical processor, as many as the free memory holds
size_t Slots() {
    // what programs can still have, the file cache's share included; free pages alone are few on a busy system
    uint64_t free_memory = uint64_t(sysconf(_SC_AVPHYS_PAGES)) * uint64_t(sysconf(_SC_PAGESIZE));
    std::ifstream info("/proc/meminfo");
    for (std::string line; std::getline(info, line);)
        if (line.starts_with("MemAvailable:")) free_memory = std::strtoull(line.c_str() + 13, nullptr, 10) * 1024;
    size_t by_memory = size_t(free_memory / kJobMemory);
    size_t by_cpu = std::max(1u, std::thread::hardware_concurrency());
    return std::clamp<size_t>(std::min(by_memory, by_cpu), 1, 64);
}

// the biggest files first, as many at once as Slots allows; an object is moved to its name once whole
bool Compile(const std::string& clang, std::vector<Job>& jobs, Processes& run) {
    std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) { return a.bytes > b.bytes; });
    size_t slots = Slots();
    LOGR("Game code: compiling %zu files, %zu at a time", jobs.size(), slots);
    for (const Job& job : jobs) g_progress.bytes_total += job.bytes;
    g_progress.files_total = uint32_t(jobs.size());
    g_progress.first_wave = uint32_t(std::min(slots, jobs.size()));
    g_progress.compile_start = NowMs();
    g_progress.stage = Stage::Compiling;

    std::vector<std::pair<pid_t, const Job*>> running;
    size_t next = 0;
    while (next < jobs.size() || !running.empty()) {
        for (; running.size() < slots && next < jobs.size(); next++) {
            const Job& job = jobs[next];
            std::vector<std::string> command{clang};
            command.insert(command.end(), std::begin(kCompileFlags), std::end(kCompileFlags));
            command.insert(command.end(), {"-isystem", (CompilerDir() / "include" / "freestanding").string(),
                                           "-I" + (CompilerDir() / "include").string(), "-c",
                                           job.source.filename().string(), "-o",
                                           job.object.filename().string() + ".tmp"});
            pid_t child = run.Start(command, job.source.parent_path());
            if (!child) {
                RecordFailure("clang++ could not be started.");
                return run.Cancel();
            }
            running.push_back({child, &job});
        }
        bool ok = false;
        pid_t done = run.WaitAny(ok);
        if (!done) return false;
        auto it = std::find_if(running.begin(), running.end(), [&](auto& r) { return r.first == done; });
        if (it == running.end()) continue;
        const Job& job = *it->second;
        running.erase(it);
        std::string name = job.source.filename().string();
        if (!ok) {
            RecordFailure("Compiling " + name + " failed.");
            return run.Cancel();
        }
        fs::path temp = job.object;
        temp += ".tmp";
        std::error_code ec;
        fs::rename(temp, job.object, ec);
        if (ec) {
            RecordFailure("Saving the compiled " + name + " failed.");
            return run.Cancel();
        }
        g_progress.bytes_done += job.bytes;
        g_progress.files_done++;
    }
    return true;
}

// the objects into the shared object, then the stamp says what it was built from. Functions the executable
// overrides stay undefined references here and bind to the executable when it loads the code.
bool Link(const std::string& clang, const Target& target, Processes& run) {
    const Image& image = *target.image;
    fs::path temp = CodeLib(image);
    temp += ".tmp";
    // without the system's libraries: what the code calls of them, the executable has loaded
    std::vector<std::string> command{clang, "-shared", "-nostdlib", "-Wl,-z,lazy", "-o", temp.string(), "x86_func_mapping.o"};
    if (HasLld()) command.insert(command.begin() + 1, "-fuse-ld=lld");
    for (uint32_t i = 0; i < PartitionCount(image); i++) command.push_back("x86_recomp." + std::to_string(i) + ".o");
    if (!run.Start(command, WorkDir(image))) return RecordFailure("The linker could not be started.");
    bool ok = false;
    if (!run.WaitAny(ok)) return false;
    std::error_code ec;
    if (ok) fs::rename(temp, CodeLib(image), ec);
    if (!ok || ec) return RecordFailure("Linking " + CodeLib(image).filename().string() + " failed.");
    std::ofstream(StampFile(image)) << target.stamp << "\n";
    return true;
}

bool Build(std::vector<Target>& targets) {
    // a build cut short must not look finished: the code goes first, as code without a stamp can look current, and then
    // the stamp, which comes back with the linked code
    for (const Target& target : targets) {
        std::error_code ec;
        fs::remove(CodeLib(*target.image), ec);
        if (ec) continue;  // in use: its old stamp still says it is out of date
        fs::remove(StampFile(*target.image), ec);
    }
    std::string clang = FindClang();
    Processes run;
    if (!Translate(targets, run)) return false;
    std::vector<Job> jobs;
    for (const Target& target : targets) AddJobs(*target.image, jobs);
    if (!Compile(clang, jobs, run)) return false;
    g_progress.stage = Stage::Linking;
    for (const Target& target : targets)
        if (!Link(clang, target, run)) return false;
    g_progress.stage = Stage::Ready;
    return true;
}

// what stops a build before it starts, for the player to fix; empty when nothing does
std::string Blocker(const std::vector<Target>& targets) {
    const char* missing = "The compiler folder is missing files. Extract the whole release again, then start the game.";
    if (access((CompilerDir() / "xbe_recomp").c_str(), X_OK) != 0) return missing;
    if (FindClang().empty())
        return "Preparing the game needs the clang compiler. Install it (the package is named clang on most systems), "
               "then start the game again.";
    if (!HasLinker())
        return "Preparing the game needs a linker. Install one (the package is named lld or binutils on most systems), "
               "then start the game again.";
    for (const Target& target : targets) {
        if (target.image->config.empty()) return missing;
        std::error_code ec;
        fs::create_directories(WorkDir(*target.image), ec);
        if (ec) return "The game's folder cannot be written to. Move it somewhere you can write to, such as your home folder.";
    }
    struct statvfs disk {};
    if (statvfs(CompilerDir().c_str(), &disk) == 0 && uint64_t(disk.f_bavail) * disk.f_frsize < kDiskNeeded)
        return "Preparing the game needs 1 GB of free space on the drive it is on.";
    return {};
}

std::string StageText() {
    switch (g_progress.stage.load()) {
        case Stage::Translating: return "Translating the game's code";
        case Stage::Compiling:
            return "Compiling the game's code, file " +
                   std::to_string(std::min(g_progress.files_done + 1, g_progress.files_total.load())) + " of " +
                   std::to_string(g_progress.files_total);
        case Stage::Linking: return "Linking the game's code";
        default: return "The game's code is built";
    }
}

// from the rate the files compiled so far went at, once every compiler has finished one
std::string TimeLeftText() {
    if (g_progress.stage != Stage::Compiling) return {};
    uint64_t done = g_progress.bytes_done;
    if (g_progress.files_done < g_progress.first_wave || !done) return "Working out the time left";
    double elapsed = double(NowMs() - g_progress.compile_start);
    double left = elapsed * double(g_progress.bytes_total - done) / double(done);
    int minutes = int(left / 60000.0 + 0.5);
    if (minutes < 1) return "Less than a minute left";
    return "About " + std::to_string(minutes) + (minutes == 1 ? " minute left" : " minutes left");
}

// translating and linking are short ends of the bar, compiling the middle
float Fraction() {
    switch (g_progress.stage.load()) {
        case Stage::Translating: return 0.0f;
        case Stage::Compiling:
            return 0.02f + 0.96f * (g_progress.bytes_total ? float(g_progress.bytes_done) / float(g_progress.bytes_total) : 0.0f);
        case Stage::Linking: return 0.99f;
        default: return 1.0f;
    }
}

std::string CompileLogTail() {
    constexpr size_t kTailBytes = 1500;
    std::ifstream f(CompileLog(), std::ios::binary | std::ios::ate);
    if (!f) return {};
    std::streamoff size = f.tellg();
    std::streamoff start = size > std::streamoff(kTailBytes) ? size - std::streamoff(kTailBytes) : 0;
    std::string tail(size_t(size - start), '\0');
    f.seekg(start);
    f.read(tail.data(), std::streamsize(tail.size()));
    if (start) tail.erase(0, tail.find('\n') + 1);  // from a whole line
    return tail;
}

std::string FailureText() {
    return "Preparing the game failed. " + g_failure + " The full details are in " + CompileLog().string() + ".";
}

std::wstring Wide(const std::string& text) { return std::wstring(text.begin(), text.end()); }

// one build at a time: a second copy of the game started meanwhile waits for it, then finds the code current
struct BuildLock {
    BuildLock() {
        fd = open((ExeDir() / ".game_code.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
        if (fd >= 0) flock(fd, LOCK_EX);
    }
    ~BuildLock() {
        if (fd >= 0) close(fd);
    }
    int fd = -1;
};

// the build behind a small window: the step, the time left and a bar; closing it cancels. False when it failed or
// was cancelled, after telling the player why
bool BuildWithWindow(std::vector<Target>& targets) {
    if (std::string blocker = Blocker(targets); !blocker.empty()) {
        Tell(Wide(blocker).c_str());
        return false;
    }
    std::atomic<bool> finished{false};
    bool ok = false;
    std::thread worker([&] {
        ok = Build(targets);
        finished = true;
    });
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    std::string title;
    for (const wchar_t* c = kGame.short_title; *c; c++) title += char(*c);
    if (SDL_Init(SDL_INIT_VIDEO)) SDL_CreateWindowAndRenderer(title.c_str(), 560, 150, 0, &window, &renderer);
    std::string said;
    while (!finished) {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) g_progress.cancel = true;
        std::string step = StageText(), left = TimeLeftText();
        if (renderer) {
            SDL_SetRenderDrawColor(renderer, 10, 11, 10, 255);
            SDL_RenderClear(renderer);
            SDL_SetRenderDrawColor(renderer, 227, 232, 219, 255);
            SDL_RenderDebugText(renderer, 24, 24, "Preparing the game for its first start");
            SDL_RenderDebugText(renderer, 24, 52, step.c_str());
            SDL_RenderDebugText(renderer, 24, 70, left.c_str());
            SDL_FRect bar{24, 100, 512, 14};
            SDL_SetRenderDrawColor(renderer, 28, 33, 26, 255);
            SDL_RenderFillRect(renderer, &bar);
            bar.w *= Fraction();
            SDL_SetRenderDrawColor(renderer, 145, 158, 130, 255);
            SDL_RenderFillRect(renderer, &bar);
            SDL_RenderPresent(renderer);
        } else if (step != said) {
            Say(step);  // no display for the window: the terminal gets the steps
            said = step;
        }
        SDL_Delay(50);
    }
    worker.join();
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    if (!ok && !g_progress.cancel) Tell(Wide(FailureText()).c_str());
    return ok;
}

// Current passes code without a stamp, but a launcher looks for the stamp to see that setup is done
void WriteMissingStamps(const GameFiles& game, const std::vector<Image>& images) {
    for (const Image& image : images) {
        Target target{&image};
        std::error_code ec;
        if (fs::exists(StampFile(image), ec) || !ReadXbe(game, image.xbe.c_str(), target.xbe)) continue;
        if (StampFor(image, target.xbe, target.stamp) && Current(target))
            std::ofstream(StampFile(image)) << target.stamp << "\n";
    }
}

}  // namespace

// The launcher's setup step (--prepare): no window, nothing asked. Progress goes to standard output as
// "progress <0-1> <text>" lines, a failure as its reason last, and the exit code says which.
int PrepareGameCodeOnly(const GameFiles& game) {
    BuildLock lock;
    std::vector<Image> images = Images();
    std::vector<Target> stale = StaleTargets(game, images);
    if (stale.empty()) {
        WriteMissingStamps(game, images);
        Say("progress 1 Already built");
        return 0;
    }
    if (std::string blocker = Blocker(stale); !blocker.empty()) {
        Say(blocker);
        return 1;
    }
    std::atomic<bool> finished{false};
    bool ok = false;
    std::thread worker([&] {
        ok = Build(stale);
        finished = true;
    });
    std::string last;
    int64_t said = 0;
    while (!finished) {
        char number[16];
        std::snprintf(number, sizeof number, "%.3f", Fraction());
        std::string text = StageText();
        if (std::string left = TimeLeftText(); !left.empty()) text += ". " + left;
        std::string line = std::string("progress ") + number + " " + text;
        if (line != last || NowMs() - said > 60000) {  // a line a minute at least, so the step never looks stuck
            Say(line);
            last = line;
            said = NowMs();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    worker.join();
    if (ok) {
        Say("progress 1 The game's code is built");
        return 0;
    }
    if (std::string tail = CompileLogTail(); !tail.empty()) Say(tail);
    Say(FailureText());
    return 1;
}

bool PrepareGameCode(const GameFiles& game) {
    std::vector<Image> images = Images();
    {
        BuildLock lock;
        std::vector<Target> stale = StaleTargets(game, images);
        for (const Target& target : stale) LOGR("Game code: building %s.so", target.image->exe.c_str());
        if (!stale.empty() && !BuildWithWindow(stale)) return false;
    }
    for (const Image& image : images)
        if (image.xbe == IMAGE_XBE && dispatch::Load(CodeLib(image))) return true;
    Tell(L"The game's code could not be loaded, see the log in the logs folder.");
    return false;
}

}  // namespace app
