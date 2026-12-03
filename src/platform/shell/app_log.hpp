// Where the game's messages go. On Windows the game is a window app with no
// console of its own: started from a terminal it prints there, redirected it
// writes where it was sent, and every run also keeps a log in the user data
// folder (this run's and the one before, each capped), so nothing grows
// without end.
#pragma once

#include <SDL3/SDL.h>

#include "build_info.hpp"

#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <streambuf>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace shell {

// Connects the standard streams to whoever started the game: a pipe or a
// file it was redirected to, else the terminal it was started from. Returns
// false when nobody sees them (started from Explorer or a shortcut).
inline bool connect_terminal() {
#if defined(_WIN32)
    const auto sent_somewhere = [](DWORD which) {
        const HANDLE h = GetStdHandle(which);
        if (h == nullptr || h == INVALID_HANDLE_VALUE) return false;
        const DWORD type = GetFileType(h);
        return type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE;
    };
    if (sent_somewhere(STD_OUTPUT_HANDLE) || sent_somewhere(STD_ERROR_HANDLE)) return true;
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return false;
    FILE* reopened = nullptr;
    (void)freopen_s(&reopened, "CONOUT$", "w", stdout);
    (void)freopen_s(&reopened, "CONOUT$", "w", stderr);
    std::cout.clear();
    std::cerr.clear();
    return true;
#else
    return true;
#endif
}

// std::cout and std::cerr go both to the terminal (when there is one) and
// to the log file (once it is open).
class AppLog {
public:
    static constexpr std::uintmax_t kRunLimit = 1024 * 1024;  // bytes per run

    explicit AppLog(bool terminal)
        : terminal_(terminal),
          out_(this, terminal ? std::cout.rdbuf() : nullptr),
          err_(this, terminal ? std::cerr.rdbuf() : nullptr) {
        old_out_ = std::cout.rdbuf(&out_);
        old_err_ = std::cerr.rdbuf(&err_);
        SDL_SetLogOutputFunction(&AppLog::sdl_output, nullptr);
    }

    ~AppLog() {
        std::cout.flush();
        std::cerr.flush();
        std::cout.rdbuf(old_out_);
        std::cerr.rdbuf(old_err_);
    }

    AppLog(const AppLog&) = delete;
    AppLog& operator=(const AppLog&) = delete;

    bool terminal() const { return terminal_; }
    const std::filesystem::path& path() const { return path_; }

    // skyroads.log in `folder`; the previous run's becomes skyroads.old.log
    // (the one before that is dropped).
    void open(const std::filesystem::path& folder) {
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        path_ = folder / "skyroads.log";
        const std::filesystem::path old = folder / "skyroads.old.log";
        if (std::filesystem::exists(path_, ec)) {
            std::filesystem::remove(old, ec);
            std::filesystem::rename(path_, old, ec);
        }
        file_.open(path_, std::ios::binary | std::ios::trunc);
        if (!file_) {
            path_.clear();
            return;
        }
        char when[32] = {};
        const std::time_t now = std::time(nullptr);
        if (const std::tm* local = std::localtime(&now)) std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", local);
        file_ << "SkyRoads Definitive " << SKYROADS_VERSION << " (" << SKYROADS_COMMIT << ") log, " << when
              << '\n';
        file_.flush();
    }

private:
    class Tee : public std::streambuf {
    public:
        Tee(AppLog* log, std::streambuf* terminal) : log_(log), terminal_(terminal) {}

    protected:
        int overflow(int c) override {
            if (c == traits_type::eof()) return traits_type::not_eof(c);
            const char ch = traits_type::to_char_type(c);
            xsputn(&ch, 1);
            return c;
        }
        std::streamsize xsputn(const char* s, std::streamsize n) override {
            if (terminal_) terminal_->sputn(s, n);
            log_->write(s, n);
            return n;
        }
        int sync() override {
            if (terminal_) terminal_->pubsync();
            log_->flush();
            return 0;
        }

    private:
        AppLog* log_;
        std::streambuf* terminal_;
    };

    void write(const char* s, std::streamsize n) {
        if (!file_.is_open() || full_) return;
        if (written_ + std::uintmax_t(n) > kRunLimit) {
            full_ = true;
            file_ << "\n[log stopped at 1 MB]\n";
            file_.flush();
            return;
        }
        file_.write(s, n);
        written_ += std::uintmax_t(n);
    }

    void flush() {
        if (file_.is_open()) file_.flush();
    }

    // SDL's messages (SDL_Log and SDL's own) join the rest.
    static void SDLCALL sdl_output(void*, int, SDL_LogPriority priority, const char* message) {
        if (priority >= SDL_LOG_PRIORITY_ERROR) {
            std::cerr << "error: ";
        } else if (priority == SDL_LOG_PRIORITY_WARN) {
            std::cerr << "warning: ";
        }
        std::cerr << message << std::endl;
    }

    bool terminal_;
    Tee out_, err_;
    std::streambuf* old_out_ = nullptr;
    std::streambuf* old_err_ = nullptr;
    std::ofstream file_;
    std::filesystem::path path_;
    std::uintmax_t written_ = 0;
    bool full_ = false;
};

// A fatal error nobody would otherwise see: a message box naming the log.
inline void show_fatal_error(const AppLog& log, const std::string& what) {
    if (log.terminal()) return;
    std::string text = "SkyRoads Definitive stopped:\n\n" + what;
    // The usual cause of a window or graphics failure, in plain words.
    if (what.find("EGL") != std::string::npos || what.find("GL") != std::string::npos ||
        what.find("CreateWindow") != std::string::npos) {
        text += "\n\nThe graphics card or its driver could not start the picture output the game "
                "uses (Direct3D 11, through ANGLE). Updating the graphics driver usually helps.";
    }
    if (!log.path().empty()) text += "\n\nDetails are in\n" + log.path().string();
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "SkyRoads Definitive", text.c_str(), nullptr);
}

} // namespace shell
