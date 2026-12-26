/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_storage_model.hpp"

#include <map>
#include <string>

namespace {

SettingsStorageModel::SpaceProbe probe_from(
    const std::map<std::string, std::pair<std::uintmax_t, std::uintmax_t>> &spaces)
{
    return [&spaces](const std::string &path,
                     std::uintmax_t &capacity,
                     std::uintmax_t &available) {
        const auto found = spaces.find(path);
        if (found == spaces.end()) return false;
        capacity = found->second.first;
        available = found->second.second;
        return true;
    };
}

SettingsStorageModel::DeviceTypeProbe type_probe_from(
    const std::map<std::string, SettingsMmcDeviceType> &types)
{
    return [&types](const std::string &device_name) {
        const auto found = types.find(device_name);
        return found == types.end() ? SettingsMmcDeviceType::Unknown : found->second;
    };
}

} // namespace

TEST_CASE("format_bytes formats byte counts")
{
    CHECK(SettingsStorageModel::format_bytes(0) == "0 B");
    CHECK(SettingsStorageModel::format_bytes(1023) == "1023 B");
    CHECK(SettingsStorageModel::format_bytes(1024) == "1.0 KiB");
    CHECK(SettingsStorageModel::format_bytes(5ULL * 1024 * 1024 * 1024) == "5.0 GiB");
}

TEST_CASE("read_from_mount_table selects the matching MMC mount")
{
    const std::string mixed_mmc_mounts =
        "/dev/mmcblk0p1 /boot vfat rw 0 0\n"
        "/dev/mmcblk0p2 / ext4 rw 0 0\n"
        "/dev/mmcblk1p1 /media/SD\\040Card exfat rw 0 0\n"
        "/dev/nvme0n1p1 /home ext4 rw 0 0\n";
    const std::map<std::string, std::pair<std::uintmax_t, std::uintmax_t>> mixed_spaces = {
        {"/boot", {512, 128}},
        {"/", {4096, 1536}},
        {"/media/SD Card", {32768, 24576}},
        {"/home", {8192, 4096}},
    };
    const std::map<std::string, SettingsMmcDeviceType> mixed_types = {
        {"mmcblk0", SettingsMmcDeviceType::Mmc},
        {"mmcblk1", SettingsMmcDeviceType::Sd},
    };
    const SettingsStorageInfo mixed = SettingsStorageModel::read_from_mount_table(
        mixed_mmc_mounts, probe_from(mixed_spaces), type_probe_from(mixed_types));
    CHECK(mixed.valid);
    CHECK(mixed.mount_path == "/media/SD Card");
    CHECK(mixed.total_bytes == 32768);
    CHECK(mixed.available_bytes == 24576);

    const SettingsStorageInfo emmc_only = SettingsStorageModel::read_from_mount_table(
        "/dev/mmcblk0p2 / ext4 rw 0 0\n",
        probe_from(mixed_spaces),
        type_probe_from(mixed_types));
    CHECK(!emmc_only.valid);

    const std::string partitioned_sd_mounts =
        "/dev/mmcblk1p1 /media/SD\\040Boot vfat rw 0 0\n"
        "/dev/mmcblk1p2 /media/SD\\040Data exfat rw 0 0\n";
    const std::map<std::string, std::pair<std::uintmax_t, std::uintmax_t>> separate_spaces = {
        {"/media/SD Boot", {512, 128}},
        {"/media/SD Data", {32768, 24576}},
    };
    const std::map<std::string, SettingsMmcDeviceType> sd_types = {
        {"mmcblk1", SettingsMmcDeviceType::Sd},
    };
    const SettingsStorageInfo separate = SettingsStorageModel::read_from_mount_table(
        partitioned_sd_mounts, probe_from(separate_spaces), type_probe_from(sd_types));
    CHECK(separate.valid);
    CHECK(separate.mount_path == "/media/SD Data");
    CHECK(separate.total_bytes == 32768);
    CHECK(separate.available_bytes == 24576);

    const std::string host_mounts =
        "/dev/nvme0n1p2 / ext4 rw 0 0\n"
        "tmpfs /tmp tmpfs rw 0 0\n";
    const SettingsStorageInfo host = SettingsStorageModel::read_from_mount_table(
        host_mounts, probe_from(mixed_spaces), type_probe_from(mixed_types));
    CHECK(!host.valid);

    const std::string malformed_mmc =
        "/dev/notmmcblk0p1 /fake ext4 rw 0 0\n"
        "/dev/mmcblkXp1 /also-fake ext4 rw 0 0\n";
    const SettingsStorageInfo malformed = SettingsStorageModel::read_from_mount_table(
        malformed_mmc, probe_from(mixed_spaces), type_probe_from(mixed_types));
    CHECK(!malformed.valid);

    const std::map<std::string, std::pair<std::uintmax_t, std::uintmax_t>> invalid_space = {
        {"/", {1024, 2048}},
    };
    const SettingsStorageInfo invalid = SettingsStorageModel::read_from_mount_table(
        "/dev/mmcblk1p2 / ext4 rw 0 0\n",
        probe_from(invalid_space),
        type_probe_from(sd_types));
    CHECK(!invalid.valid);

    const SettingsStorageInfo no_type_probe = SettingsStorageModel::read_from_mount_table(
        partitioned_sd_mounts, probe_from(separate_spaces), {});
    CHECK(!no_type_probe.valid);
}

TEST_CASE("read_internal_from_mount_table prefers rootfs on MMC")
{
    // CardputerQ has no SD card: internal storage reports the eMMC rootfs.
    const std::string q_internal_mounts =
        "/dev/mmcblk0p67 /boot/efi vfat rw 0 0\n"
        "/dev/mmcblk0p68 / ext4 rw 0 0\n"
        "/dev/mmcblk0p69 /home/arduino ext4 rw 0 0\n";
    const std::map<std::string, std::pair<std::uintmax_t, std::uintmax_t>> q_spaces = {
        {"/boot/efi", {512, 340}},
        {"/", {10500, 3200}},
        {"/home/arduino", {3900, 2600}},
    };
    const std::map<std::string, SettingsMmcDeviceType> q_types = {
        {"mmcblk0", SettingsMmcDeviceType::Mmc},
    };
    const SettingsStorageInfo internal = SettingsStorageModel::read_internal_from_mount_table(
        q_internal_mounts, probe_from(q_spaces), type_probe_from(q_types));
    CHECK(internal.valid);
    CHECK(internal.mount_path == "/");
    CHECK(internal.total_bytes == 10500);
    CHECK(internal.available_bytes == 3200);

    // If root is not on MMC, internal storage falls back to the largest MMC mount.
    const SettingsStorageInfo internal_fallback =
        SettingsStorageModel::read_internal_from_mount_table(
            "/dev/nvme0n1p1 / ext4 rw 0 0\n"
            "/dev/mmcblk0p69 /home/arduino ext4 rw 0 0\n",
            probe_from(q_spaces),
            type_probe_from(q_types));
    CHECK(internal_fallback.valid);
    CHECK(internal_fallback.mount_path == "/home/arduino");
    CHECK(internal_fallback.total_bytes == 3900);
    CHECK(internal_fallback.available_bytes == 2600);

    // SD and internal probes select different device types.
    const std::map<std::string, SettingsMmcDeviceType> sd_only_types = {
        {"mmcblk1", SettingsMmcDeviceType::Sd},
    };
    const std::map<std::string, std::pair<std::uintmax_t, std::uintmax_t>> sd_only_spaces = {
        {"/media/SD Card", {32768, 24576}},
    };
    CHECK(!SettingsStorageModel::read_internal_from_mount_table(
               "/dev/mmcblk1p1 /media/SD\\040Card exfat rw 0 0\n",
               probe_from(sd_only_spaces),
               type_probe_from(sd_only_types))
               .valid);
    CHECK(!SettingsStorageModel::read_internal_from_mount_table(
               "/dev/nvme0n1p2 / ext4 rw 0 0\n",
               probe_from(q_spaces),
               type_probe_from(q_types))
               .valid);
}

#if !defined(CONFIG_APPLAUNCH_TARGET_SD_MMC_STORAGE) || !defined(__linux__)
TEST_CASE("standalone and SDL builds do not expose host root")
{
    // Standalone and SDL builds have no target MMC contract and must not expose host `/`.
    CHECK(!SettingsStorageModel::read().valid);
    CHECK(!SettingsStorageModel::read_internal().valid);
}
#endif
