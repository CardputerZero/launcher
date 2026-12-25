/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <signal.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace bluetooth_rfkill_test {

struct Fixture {
    std::string root;
    std::string sysfs;
    std::string command;
    std::string device;

    Fixture() = default;
    Fixture(const Fixture &) = delete;
    Fixture &operator=(const Fixture &) = delete;
    Fixture(Fixture &&other) noexcept
        : root(std::move(other.root)),
          sysfs(std::move(other.sysfs)),
          command(std::move(other.command)),
          device(std::move(other.device))
    {
        other.root.clear();
    }
    Fixture &operator=(Fixture &&other) noexcept
    {
        if (this != &other) {
            if (!root.empty()) {
                std::error_code error;
                std::filesystem::remove_all(root, error);
            }
            root = std::move(other.root);
            sysfs = std::move(other.sysfs);
            command = std::move(other.command);
            device = std::move(other.device);
            other.root.clear();
        }
        return *this;
    }

    ~Fixture()
    {
        if (!root.empty()) {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }
    }
};

struct Controller {
    std::string name = "rfkill0";
    std::string type = "bluetooth";
    std::string soft = "0";
    std::string hard = "0";
    bool write_type = true;
    bool write_soft = true;
    bool write_hard = true;
};

inline bool write_text(const std::string &path, const std::string &text, mode_t mode = 0644)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output)
        return false;
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
    output.close();
    if (!output)
        return false;
    return chmod(path.c_str(), mode) == 0;
}

inline bool make_sysfs(const std::string &sysfs, const std::vector<Controller> &controllers)
{
    std::error_code error;
    std::filesystem::create_directories(sysfs, error);
    if (error)
        return false;
    for (const auto &controller : controllers) {
        const std::string directory = sysfs + "/" + controller.name;
        std::filesystem::create_directories(directory, error);
        if (error)
            return false;
        if (controller.write_type && !write_text(directory + "/type", controller.type + "\n"))
            return false;
        if (controller.write_soft && !write_text(directory + "/soft", controller.soft + "\n"))
            return false;
        if (controller.write_hard && !write_text(directory + "/hard", controller.hard + "\n"))
            return false;
    }
    return true;
}

inline Fixture make_fixture(const std::string &tag)
{
    Fixture fixture;
    std::string pattern = "/tmp/cp0-rfkill-" + tag + "-XXXXXX";
    std::vector<char> path(pattern.begin(), pattern.end());
    path.push_back('\0');
    char *created = mkdtemp(path.data());
    if (!created)
        return fixture;
    fixture.root = created;
    fixture.sysfs = fixture.root + "/sys";
    fixture.command = fixture.root + "/rfkill";
    fixture.device = fixture.root + "/dev-rfkill";
    write_text(fixture.device, "rfkill", 0600);
    return fixture;
}

inline bool rewrite_status(const Fixture &fixture,
                           const std::string &controller,
                           const std::string &soft,
                           const std::string &hard)
{
    const std::string directory = fixture.sysfs + "/" + controller;
    return write_text(directory + "/soft", soft + "\n") &&
           write_text(directory + "/hard", hard + "\n");
}

inline bool write_script(const std::string &path, const std::string &body)
{
    return write_text(path, "#!/bin/sh\n" + body, 0755);
}

inline bool wait_for_file(const std::string &path, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (access(path.c_str(), F_OK) == 0)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return access(path.c_str(), F_OK) == 0;
}

inline bool wait_for_process_exit(pid_t pid, std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (kill(pid, 0) != 0)
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return kill(pid, 0) != 0;
}

inline pid_t read_pid_file(const std::string &path)
{
    std::ifstream input(path);
    long value = -1;
    if (!(input >> value))
        return -1;
    return static_cast<pid_t>(value);
}

inline std::string read_state_file(const std::string &path)
{
    std::ifstream input(path);
    std::string value;
    std::getline(input, value);
    return value;
}

} // namespace bluetooth_rfkill_test
