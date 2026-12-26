/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "cp0_nm_status_policy.hpp"

#include <memory>

/*
 * Reads NetworkManager over the system bus (org.freedesktop.NetworkManager) on
 * a private worker thread with its own GMainContext, and keeps a flattened
 * snapshot up to date from PropertiesChanged / DeviceAdded / DeviceRemoved.
 *
 * The client never touches LVGL: consumers either poll snapshot() or refresh
 * their UI from the LVGL thread. When the bus or NetworkManager is missing,
 * available() stays false and callers fall back to the nmcli reader.
 */
namespace cp0_nm_status {

class Client
{
public:
    Client();
    ~Client();

    Client(const Client &) = delete;
    Client &operator=(const Client &) = delete;

    /*
     * Lifecycle calls are not thread-safe against each other: call start() once
     * from the owning thread (repeated start() is a no-op) and stop() from that
     * same thread (repeated stop() is safe). The destructor stops the worker.
     */
    void start();
    void stop();

    /*
     * True once the system bus and NetworkManager are reachable AND the first
     * complete snapshot has been published. Until then callers keep using the
     * nmcli fallback, so a half-built snapshot is never observed.
     */
    bool available() const;
    /* Latest flattened state; a copy, safe to call from any thread. */
    Snapshot snapshot() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cp0_nm_status
