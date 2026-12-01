// The Linux child process: pipe2, fork/execvp, poll in the wait loop, wait4 for the numbers.

#include "process.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <patick/clock.hpp>
#include <patick/tsc.hpp>

namespace patick::tools {
namespace {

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

std::uint64_t timeval_ns(const timeval& value) {
    return static_cast<std::uint64_t>(value.tv_sec) * 1'000'000'000ull +
           static_cast<std::uint64_t>(value.tv_usec) * 1'000ull;
}

void sleep_short() {
    timespec pause{};
    pause.tv_nsec = 100'000;  // the child is exiting: a scheduler tick of patience, not a poll loop
    nanosleep(&pause, nullptr);
}

int report_child_error(int fd, int code) {
    const ssize_t written = write(fd, &code, sizeof code);
    return written == static_cast<ssize_t>(sizeof code) ? 0 : 1;
}

}  // namespace

process_result run_process(const process_request& request) {
    process_result result;
    if (request.argv.empty()) {
        result.spawn_error = "empty argv";
        return result;
    }

    int out_pipe[2] = {-1, -1};
    if (pipe2(out_pipe, O_CLOEXEC) != 0) {
        result.spawn_error = std::strerror(errno);
        return result;
    }
    int err_pipe[2] = {-1, -1};
    if (pipe2(err_pipe, O_CLOEXEC) != 0) {
        result.spawn_error = std::strerror(errno);
        close(out_pipe[0]);
        close(out_pipe[1]);
        return result;
    }

    std::vector<char*> argv;
    argv.reserve(request.argv.size() + 1);
    for (const std::string& argument : request.argv) {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);

    const reference_clock wall = reference();
    const bool have_wall = wall.now != nullptr && wall.hz != 0;
    const std::uint64_t started = have_wall ? wall.now() : 0;

    const pid_t pid = fork();
    if (pid < 0) {
        result.spawn_error = std::strerror(errno);
        close(out_pipe[0]);
        close(out_pipe[1]);
        close(err_pipe[0]);
        close(err_pipe[1]);
        return result;
    }
    if (pid == 0) {
        // The child: stdout becomes the pipe, and the error pipe survives an exec that fails.
        if (dup2(out_pipe[1], STDOUT_FILENO) < 0) _exit(report_child_error(err_pipe[1], errno));
        close(out_pipe[0]);
        close(out_pipe[1]);
        close(err_pipe[0]);
        execvp(argv[0], argv.data());
        _exit(report_child_error(err_pipe[1], errno));
    }

    close(out_pipe[1]);
    close(err_pipe[1]);
    int child_error = 0;
    ssize_t reported = 0;
    do {
        reported = read(err_pipe[0], &child_error, sizeof child_error);
    } while (reported < 0 && errno == EINTR);
    close(err_pipe[0]);
    if (reported == static_cast<ssize_t>(sizeof child_error)) {
        result.spawn_error = std::strerror(child_error);
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        close(out_pipe[0]);
        return result;
    }
    result.spawned = true;

    const int fd = out_pipe[0];
    bool eof = false;
    bool timed_out = false;
    bool killed = false;
    bool reaped = false;
    int status = 0;
    rusage usage{};

    for (;;) {
        if (!eof && !timed_out) {
            int wait_ms = -1;
            if (have_wall) {
                const std::uint64_t now = wall.now();
                if (now >= started) {
                    const std::uint64_t elapsed = ticks_to_ns(now - started, wall.hz);
                    if (elapsed >= request.timeout_ns) {
                        timed_out = true;
                    } else {
                        const std::uint64_t remaining = request.timeout_ns - elapsed;
                        wait_ms = static_cast<int>((remaining + 999'999ull) / 1'000'000ull);
                    }
                } else {
                    wait_ms = 0;
                }
            }
            if (!timed_out) {
                pollfd entry{fd, POLLIN, 0};
                const int ready = poll(&entry, 1, wait_ms);
                if (ready > 0) {
                    char buffer[8192];
                    const ssize_t got = read(fd, buffer, sizeof buffer);
                    if (got > 0) {
                        append_output(result, buffer, static_cast<std::size_t>(got),
                                      request.stdout_cap);
                    } else if (got < 0 && errno == EINTR) {
                        continue;
                    } else {
                        eof = true;
                    }
                } else if (ready == 0) {
                    timed_out = true;
                } else if (errno != EINTR) {
                    eof = true;
                }
            }
        } else {
            sleep_short();
        }

        const pid_t done = wait4(pid, &status, WNOHANG, &usage);
        if (done == pid) {
            reaped = true;
            break;
        }
        if (done < 0 && errno != EINTR) break;  // ECHILD: there is nothing left to wait for
        if (timed_out && !killed) {
            kill(pid, SIGKILL);
            killed = true;
        }
    }

    // Whatever the child wrote before it died is still in the pipe buffer.
    for (;;) {
        char buffer[8192];
        const ssize_t got = read(fd, buffer, sizeof buffer);
        if (got > 0) {
            append_output(result, buffer, static_cast<std::size_t>(got), request.stdout_cap);
            continue;
        }
        if (got < 0 && errno == EINTR) continue;
        break;
    }
    close(fd);

    if (!reaped) {
        while (wait4(pid, &status, 0, &usage) < 0 && errno == EINTR) {
        }
    }

    result.timed_out = timed_out;
    if (reaped && WIFEXITED(status)) {
        result.exited = true;
        result.exit_code = WEXITSTATUS(status);
    }
    if (reaped) {
        result.cpu_time_ns = timeval_ns(usage.ru_utime) + timeval_ns(usage.ru_stime);
        result.cpu_time_readable = true;
        result.cpu_time_resolution_ns = 0;
        result.involuntary_switches = static_cast<std::uint64_t>(usage.ru_nivcsw);
        result.switches_readable = true;
    }
    if (have_wall) {
        const std::uint64_t finished = wall.now();
        result.wall_ns = finished >= started ? ticks_to_ns(finished - started, wall.hz) : 0;
    }
    return result;
}

}  // namespace patick::tools
