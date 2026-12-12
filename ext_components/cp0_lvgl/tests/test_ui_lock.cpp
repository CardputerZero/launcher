/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_ui_lock.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>

namespace {

using namespace cp0::ui_lock;

std::string make_temp_dir()
{
    char pattern[] = "/tmp/cp0-ui-lock-test.XXXXXX";
    const char *dir = mkdtemp(pattern);
    assert(dir);
    return dir;
}

void write_file(const std::string &path, const std::string &content)
{
    std::ofstream stream(path, std::ios::trunc);
    stream << content;
}

std::string read_file(const std::string &path)
{
    std::ifstream stream(path);
    std::ostringstream content;
    content << stream.rdbuf();
    return content.str();
}

void fake_proc(const std::string &root, long pid, const std::string &state, unsigned long long start)
{
    const std::string dir = root + "/" + std::to_string(pid);
    mkdir(dir.c_str(), 0755);
    // comm contains spaces and ')' to exercise the last-')' parsing.
    std::string stat = std::to_string(pid) + " (my (odd) app) " + state;
    for (int field = 4; field <= 21; ++field) stat += " " + std::to_string(field);
    stat += " " + std::to_string(start) + " 23 24\n";
    write_file(dir + "/stat", stat);
}

void test_parse_line()
{
    Entry entry;
    assert(parse_line("123 456", &entry) && entry.pid == 123 && entry.start_time == 456);
    assert(parse_line("  7\t89 \r", &entry) && entry.pid == 7 && entry.start_time == 89);
    assert(!parse_line("", &entry));
    assert(!parse_line("123", &entry));
    assert(!parse_line("abc 1", &entry));
    assert(!parse_line("12 3x", &entry));
    assert(!parse_line("12 3 4", &entry));
    assert(!parse_line("-1 3", &entry));
    assert(!parse_line("0 3", &entry));
    assert(!parse_line("123456789012 3", &entry));
    assert(!parse_line("12 99999999999999999999999", &entry));
}

void test_read_start_time(const std::string &proc)
{
    fake_proc(proc, 100, "S", 5000);
    fake_proc(proc, 101, "Z", 6000);
    unsigned long long start = 0;
    assert(read_start_time(proc, 100, &start) && start == 5000);
    assert(!read_start_time(proc, 101, &start));
    assert(!read_start_time(proc, 102, &start));
    assert(!read_start_time(proc, 0, &start));

    // The real /proc agrees with itself for this process.
    assert(read_start_time("/proc", static_cast<long>(getpid()), &start));
}

void test_filter(const std::string &proc)
{
    fake_proc(proc, 200, "R", 7000);
    fake_proc(proc, 300, "S", 8000);
    bool locked = false;

    // Live entry kept and normalised; dead, reused, zombie and malformed lines dropped.
    const std::string content = "200 7000\n"
                                "  \n"
                                "garbage\n"
                                "999 1\n"
                                "300 1234\n"
                                "101 6000\n"
                                "200\t7000  ";
    assert(filter(content, proc, 1, &locked) == "200 7000\n200 7000\n");
    assert(locked);

    assert(filter("", proc, 1, &locked).empty());
    assert(!locked);

    // A line naming this process is kept but does not stop its own loop.
    assert(filter("300 8000\n", proc, 300, &locked) == "300 8000\n");
    assert(!locked);
}

void test_poll(const std::string &dir, const std::string &proc)
{
    const std::string path = dir + "/lock";
    PollResult result = poll(path, proc, 1);
    assert(!result.locked && !result.skipped);

    write_file(path, "200 7000\nbad\n999 1\n");
    result = poll(path, proc, 1);
    assert(result.locked && result.rewritten && !result.skipped);
    assert(read_file(path) == "200 7000\n");

    // Unchanged content is not rewritten.
    result = poll(path, proc, 1);
    assert(result.locked && !result.rewritten);

    // The process exits: its line goes and an empty file stays behind.
    write_file(proc + "/200/stat", "");
    result = poll(path, proc, 1);
    assert(!result.locked && result.rewritten);
    struct stat info;
    assert(stat(path.c_str(), &info) == 0 && info.st_size == 0);

    // A writer holding the flock makes the check skip instead of block.
    write_file(path, "300 8000\n");
    const int fd = open(path.c_str(), O_RDWR);
    assert(fd >= 0 && flock(fd, LOCK_EX) == 0);
    result = poll(path, proc, 1);
    assert(result.skipped);
    flock(fd, LOCK_UN);
    close(fd);
    result = poll(path, proc, 1);
    assert(result.locked && !result.skipped);

    // A directory is never treated as a lock file.
    const std::string not_file = dir + "/dir";
    mkdir(not_file.c_str(), 0755);
    result = poll(not_file, proc, 1);
    assert(result.skipped && !result.locked);
}

void test_poll_real_process(const std::string &dir)
{
    const std::string path = dir + "/real";
    const pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        pause();
        _exit(0);
    }
    unsigned long long start = 0;
    while (!read_start_time("/proc", child, &start)) usleep(1000);
    write_file(path, std::to_string(child) + " " + std::to_string(start) + "\n");
    assert(poll(path).locked);

    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
    const PollResult result = poll(path);
    assert(!result.locked && result.rewritten);
    assert(read_file(path).empty());
}

void test_poll_gate()
{
    using clock = PollGate::clock;
    PollGate gate(std::chrono::milliseconds(200));
    const auto start = clock::now();
    assert(gate.wait_ms(start) == 0);
    assert(gate.due(start));
    assert(!gate.due(start + std::chrono::milliseconds(199)));
    assert(gate.wait_ms(start + std::chrono::milliseconds(50)) == 150);
    assert(gate.due(start + std::chrono::milliseconds(200)));
    assert(!gate.due(start + std::chrono::milliseconds(300)));
    assert(gate.wait_ms(start + std::chrono::milliseconds(500)) == 0);
    assert(kPollPeriod == std::chrono::milliseconds(200));
}

} // namespace

int main()
{
    const std::string dir = make_temp_dir();
    const std::string proc = dir + "/proc";
    mkdir(proc.c_str(), 0755);

    test_parse_line();
    test_read_start_time(proc);
    test_filter(proc);
    test_poll(dir, proc);
    test_poll_real_process(dir);
    test_poll_gate();

    const std::string cleanup = "rm -rf '" + dir + "'";
    assert(std::system(cleanup.c_str()) == 0);
    std::puts("test_ui_lock: ok");
    return 0;
}
