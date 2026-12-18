/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

class LockPinSettingsModel
{
public:
    using RecordMaker = std::function<bool(const std::string &pin, std::string &record)>;

    enum class Step : uint8_t {
        Loading,
        LoadFailed,
        Menu,
        EnterCurrent,
        EnterNew,
        ConfirmNew,
        Saving,
    };

    enum class Purpose : uint8_t {
        None,
        Enable,
        Change,
        Disable,
    };

    explicit LockPinSettingsModel(RecordMaker record_maker = {});
    ~LockPinSettingsModel();

    LockPinSettingsModel(const LockPinSettingsModel &) = delete;
    LockPinSettingsModel &operator=(const LockPinSettingsModel &) = delete;

    void begin_load();
    void finish_load(bool succeeded, const std::string &record);

    Step step() const { return step_; }
    Purpose purpose() const { return purpose_; }
    bool enabled() const { return enabled_; }
    bool input_active() const;
    bool status_error() const { return status_error_; }
    const std::string &status() const { return status_; }
    const char *prompt() const;
    std::string mask() const;
    std::size_t draft_size() const { return draft_.size(); }
    bool has_invalid_record() const { return invalid_record_; }

    bool select_set();
    bool select_change();
    bool select_disable();
    bool input_digit(char digit);
    bool backspace();
    bool cancel_input();
    bool take_save_request(std::string &record);
    void finish_save(bool ok);
    void finish_save_timeout();

private:
    void clear_input_state();
    void clear_status();

    RecordMaker record_maker_;
    Step step_ = Step::Loading;
    Purpose purpose_ = Purpose::None;
    bool enabled_ = false;
    bool status_error_ = false;
    bool invalid_record_ = false;
    bool pending_save_ = false;
    std::string record_;
    std::string draft_;
    std::string new_pin_;
    std::string pending_save_record_;
    std::string status_;
};
