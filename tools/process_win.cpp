// The Windows child process: CreateProcessW, an anonymous pipe, PeekNamedPipe in the wait loop.

#include "process.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>

#include <patick/clock.hpp>
#include <patick/tsc.hpp>

namespace patick::tools {
namespace {

// What a 64 Hz scheduler tick measures on Windows: user + kernel time move in these steps.
constexpr std::uint64_t kCpuTimeResolutionNs = 15'625'000;

std::string narrow(const wchar_t* text) {
    if (text == nullptr) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<std::size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), needed, nullptr, nullptr);
    out.resize(static_cast<std::size_t>(needed) - 1);
    return out;
}

std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
    if (needed <= 1) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, out.data(), needed);
    out.resize(static_cast<std::size_t>(needed) - 1);
    return out;
}

std::string system_message(DWORD code) {
    wchar_t* text = nullptr;
    const DWORD length = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<LPWSTR>(&text), 0, nullptr);
    if (length == 0 || text == nullptr) return "windows error " + std::to_string(code);
    std::string message = narrow(text);
    LocalFree(text);
    while (!message.empty() &&
           (message.back() == '\r' || message.back() == '\n' || message.back() == ' ')) {
        message.pop_back();
    }
    return message;
}

// The quoting the C runtime parses back: a quote doubles the backslashes before it.
void append_argument(std::string& out, const std::string& argument) {
    if (!argument.empty() && argument.find_first_of(" \t\n\v\"") == std::string::npos) {
        out += argument;
        return;
    }
    out.push_back('"');
    for (std::size_t i = 0;;) {
        std::size_t backslashes = 0;
        while (i < argument.size() && argument[i] == '\\') {
            ++i;
            ++backslashes;
        }
        if (i == argument.size()) {
            out.append(backslashes * 2, '\\');
            break;
        }
        if (argument[i] == '"') {
            out.append(backslashes * 2 + 1, '\\');
        } else {
            out.append(backslashes, '\\');
        }
        out.push_back(argument[i]);
        ++i;
    }
    out.push_back('"');
}

std::string join_arguments(const std::vector<std::string>& argv) {
    std::string line;
    for (std::size_t i = 0; i < argv.size(); ++i) {
        if (i != 0) line.push_back(' ');
        append_argument(line, argv[i]);
    }
    return line;
}

HANDLE inheritable_std_handle(DWORD which) {
    const HANDLE source = GetStdHandle(which);
    if (source == nullptr || source == INVALID_HANDLE_VALUE) return nullptr;
    HANDLE copy = nullptr;
    if (DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), &copy, 0, TRUE,
                        DUPLICATE_SAME_ACCESS) == 0) {
        return nullptr;
    }
    return copy;
}

std::uint64_t filetime_ns(const FILETIME& time) {
    const std::uint64_t ticks =
        (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
    return ticks * 100ull;  // FILETIME counts 100 ns intervals
}

/// Past the cap the bytes are dropped, never the pipe: a chatty child must not block on a full pipe.
void append_output(process_result& result, const char* data, std::size_t length,
                   std::size_t cap) {
    if (length == 0) return;
    if (result.stdout_text.size() >= cap) {
        result.stdout_truncated = true;
        return;
    }
    const std::size_t room = cap - result.stdout_text.size();
    const std::size_t take = length < room ? length : room;
    result.stdout_text.append(data, take);
    if (take < length) result.stdout_truncated = true;
}

}  // namespace

process_result run_process(const process_request& request) {
    process_result result;
    if (request.argv.empty()) {
        result.spawn_error = "empty argv";
        return result;
    }

    SECURITY_ATTRIBUTES inheritable{};
    inheritable.nLength = sizeof inheritable;
    inheritable.bInheritHandle = TRUE;
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (CreatePipe(&read_pipe, &write_pipe, &inheritable, 0) == 0) {
        result.spawn_error = system_message(GetLastError());
        return result;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    const HANDLE stdin_copy = inheritable_std_handle(STD_INPUT_HANDLE);
    const HANDLE stderr_copy = inheritable_std_handle(STD_ERROR_HANDLE);

    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = stdin_copy;
    startup.hStdOutput = write_pipe;
    startup.hStdError = stderr_copy;

    const std::wstring command_line = widen(join_arguments(request.argv));
    std::vector<wchar_t> command_buffer(command_line.begin(), command_line.end());
    command_buffer.push_back(L'\0');

    const reference_clock wall = reference();
    const bool have_wall = wall.now != nullptr && wall.hz != 0;
    const std::uint64_t started = have_wall ? wall.now() : 0;

    PROCESS_INFORMATION child{};
    // No application name: CreateProcess searches PATH and appends .exe, as execvp does on Linux.
    const BOOL created = CreateProcessW(nullptr, command_buffer.data(), nullptr, nullptr, TRUE, 0,
                                        nullptr, nullptr, &startup, &child);
    CloseHandle(write_pipe);
    if (stdin_copy != nullptr) CloseHandle(stdin_copy);
    if (stderr_copy != nullptr) CloseHandle(stderr_copy);
    if (created == 0) {
        result.spawn_error = system_message(GetLastError());
        CloseHandle(read_pipe);
        return result;
    }
    result.spawned = true;
    result.cpu_time_resolution_ns = kCpuTimeResolutionNs;
    CloseHandle(child.hThread);

    bool pipe_open = true;
    bool timed_out = false;
    const auto drain = [&]() {
        bool moved = false;
        for (;;) {
            DWORD available = 0;
            if (PeekNamedPipe(read_pipe, nullptr, 0, nullptr, &available, nullptr) == 0) {
                pipe_open = false;
                return moved;
            }
            if (available == 0) return moved;
            char buffer[8192];
            const DWORD want = available < static_cast<DWORD>(sizeof buffer)
                                   ? available
                                   : static_cast<DWORD>(sizeof buffer);
            DWORD got = 0;
            if (ReadFile(read_pipe, buffer, want, &got, nullptr) == 0 || got == 0) {
                pipe_open = false;
                return moved;
            }
            append_output(result, buffer, static_cast<std::size_t>(got), request.stdout_cap);
            moved = true;
        }
    };

    for (;;) {
        // Drain first and wait after: a child that fills the pipe would otherwise never exit.
        const bool moved = drain();
        if (WaitForSingleObject(child.hProcess, 0) == WAIT_OBJECT_0) break;
        if (have_wall) {
            const std::uint64_t now = wall.now();
            if (now >= started && ticks_to_ns(now - started, wall.hz) >= request.timeout_ns) {
                timed_out = true;
                break;
            }
        }
        if (!moved) Sleep(1);
    }

    if (timed_out) {
        TerminateProcess(child.hProcess, 1);
        WaitForSingleObject(child.hProcess, INFINITE);
    }
    drain();

    DWORD code = 0;
    if (!timed_out && GetExitCodeProcess(child.hProcess, &code) != 0) {
        result.exit_code = static_cast<int>(code);
        result.exited = true;
    }
    result.timed_out = timed_out;

    FILETIME creation{};
    FILETIME exit_time{};
    FILETIME kernel{};
    FILETIME user{};
    if (GetProcessTimes(child.hProcess, &creation, &exit_time, &kernel, &user) != 0) {
        result.cpu_time_ns = filetime_ns(kernel) + filetime_ns(user);
        result.cpu_time_readable = true;
    }

    if (have_wall) {
        const std::uint64_t finished = wall.now();
        result.wall_ns = finished >= started ? ticks_to_ns(finished - started, wall.hz) : 0;
    }

    CloseHandle(read_pipe);
    CloseHandle(child.hProcess);
    return result;
}

}  // namespace patick::tools
