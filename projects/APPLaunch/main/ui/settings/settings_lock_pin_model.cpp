/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "settings_lock_pin_model.hpp"

#include "../model/lockscreen_pin.hpp"

#include <utility>

LockPinSettingsModel::LockPinSettingsModel(RecordMaker record_maker)
    : record_maker_(std::move(record_maker))
{
}

LockPinSettingsModel::~LockPinSettingsModel()
{
    clear_input_state();
}

bool LockPinSettingsModel::input_active() const
{
    return step_ == Step::EnterCurrent || step_ == Step::EnterNew || step_ == Step::ConfirmNew;
}

const char *LockPinSettingsModel::prompt() const
{
    switch (step_) {
    case Step::EnterCurrent:
        return "Enter current PIN";
    case Step::EnterNew:
        return "Enter new PIN (6 digits)";
    case Step::ConfirmNew:
        return "Confirm new PIN";
    default:
        return "";
    }
}

std::string LockPinSettingsModel::mask() const
{
    std::string masked(lockscreen_pin::kPinLength, '_');
    const std::size_t entered = draft_.size() < masked.size() ? draft_.size() : masked.size();
    for (std::size_t index = 0; index < entered; ++index) masked[index] = '*';
    return masked;
}

void LockPinSettingsModel::clear_input_state()
{
    lockscreen_pin::wipe(draft_);
    lockscreen_pin::wipe(new_pin_);
}

void LockPinSettingsModel::clear_status()
{
    status_.clear();
    status_error_ = false;
}

void LockPinSettingsModel::begin_load()
{
    clear_input_state();
    clear_status();
    record_.clear();
    pending_save_record_.clear();
    pending_save_ = false;
    enabled_ = false;
    invalid_record_ = false;
    purpose_ = Purpose::None;
    step_ = Step::Loading;
}

void LockPinSettingsModel::finish_load(bool succeeded, const std::string &record)
{
    clear_input_state();
    clear_status();
    pending_save_record_.clear();
    pending_save_ = false;
    purpose_ = Purpose::None;
    invalid_record_ = false;
    if (!succeeded) {
        enabled_ = false;
        record_.clear();
        step_ = Step::LoadFailed;
        status_ = "Lock PIN read failed";
        status_error_ = true;
        return;
    }
    if (record.empty()) {
        enabled_ = false;
        record_.clear();
        step_ = Step::Menu;
        return;
    }
    if (!lockscreen_pin::record_valid(record)) {
        enabled_ = false;
        record_.clear();
        invalid_record_ = true;
        step_ = Step::Menu;
        status_ = "Invalid PIN setting; turned off";
        status_error_ = true;
        return;
    }
    enabled_ = true;
    record_ = record;
    step_ = Step::Menu;
}

bool LockPinSettingsModel::select_set()
{
    if (step_ != Step::Menu || enabled_) return false;
    clear_input_state();
    clear_status();
    invalid_record_ = false;
    purpose_ = Purpose::Enable;
    step_ = Step::EnterNew;
    return true;
}

bool LockPinSettingsModel::select_change()
{
    if (step_ != Step::Menu || !enabled_) return false;
    clear_input_state();
    clear_status();
    purpose_ = Purpose::Change;
    step_ = Step::EnterCurrent;
    return true;
}

bool LockPinSettingsModel::select_disable()
{
    if (step_ != Step::Menu || !enabled_) return false;
    clear_input_state();
    clear_status();
    purpose_ = Purpose::Disable;
    step_ = Step::EnterCurrent;
    return true;
}

bool LockPinSettingsModel::input_digit(char digit)
{
    if (!input_active() || digit < '0' || digit > '9') return false;
    if (draft_.size() >= lockscreen_pin::kPinLength) return false;
    if (status_error_) clear_status();
    draft_.push_back(digit);
    if (draft_.size() < lockscreen_pin::kPinLength) return true;

    std::string pin = draft_;
    lockscreen_pin::wipe(draft_);
    switch (step_) {
    case Step::EnterCurrent:
        if (!lockscreen_pin::verify_pin(record_, pin)) {
            lockscreen_pin::wipe(pin);
            status_ = "Wrong PIN";
            status_error_ = true;
            return true;
        }
        if (purpose_ == Purpose::Disable) {
            lockscreen_pin::wipe(pin);
            pending_save_record_.clear();
            pending_save_ = true;
            status_ = "Saving PIN";
            status_error_ = false;
            step_ = Step::Saving;
            return true;
        }
        lockscreen_pin::wipe(pin);
        clear_status();
        step_ = Step::EnterNew;
        return true;
    case Step::EnterNew:
        new_pin_ = pin;
        lockscreen_pin::wipe(pin);
        clear_status();
        step_ = Step::ConfirmNew;
        return true;
    case Step::ConfirmNew: {
        const bool matches = pin == new_pin_;
        lockscreen_pin::wipe(new_pin_);
        if (!matches) {
            lockscreen_pin::wipe(pin);
            status_ = "PINs do not match";
            status_error_ = true;
            step_ = Step::EnterNew;
            return true;
        }
        std::string record;
        const bool created = record_maker_ ? record_maker_(pin, record)
                                           : lockscreen_pin::create_record(pin, record);
        lockscreen_pin::wipe(pin);
        if (!created || record.empty() || !lockscreen_pin::record_valid(record)) {
            lockscreen_pin::wipe(record);
            purpose_ = Purpose::None;
            step_ = Step::Menu;
            status_ = "Unable to create PIN";
            status_error_ = true;
            return true;
        }
        pending_save_record_ = std::move(record);
        pending_save_ = true;
        status_ = "Saving PIN";
        status_error_ = false;
        step_ = Step::Saving;
        return true;
    }
    default:
        lockscreen_pin::wipe(pin);
        return false;
    }
}

bool LockPinSettingsModel::backspace()
{
    if (!input_active() || draft_.empty()) return false;
    /* Overwrite the removed byte before shrinking so the digit does not linger. */
    draft_.back() = '\0';
    draft_.pop_back();
    if (status_error_) clear_status();
    return true;
}

bool LockPinSettingsModel::cancel_input()
{
    if (!input_active()) return false;
    clear_input_state();
    clear_status();
    purpose_ = Purpose::None;
    step_ = Step::Menu;
    return true;
}

bool LockPinSettingsModel::take_save_request(std::string &record)
{
    if (!pending_save_) return false;
    pending_save_ = false;
    record = pending_save_record_;
    return true;
}

void LockPinSettingsModel::finish_save(bool ok)
{
    if (step_ != Step::Saving) return;
    step_ = Step::Menu;
    if (ok) {
        if (purpose_ == Purpose::Disable) {
            enabled_ = false;
            record_.clear();
            status_ = "PIN turned off";
        } else {
            enabled_ = true;
            record_ = pending_save_record_;
            status_ = "PIN saved";
        }
        status_error_ = false;
    } else {
        status_ = "Lock PIN save failed";
        status_error_ = true;
    }
    purpose_ = Purpose::None;
    pending_save_ = false;
    pending_save_record_.clear();
    clear_input_state();
}

void LockPinSettingsModel::finish_save_timeout()
{
    if (step_ != Step::Saving) return;
    step_ = Step::Menu;
    status_ = "Lock PIN save result unknown";
    status_error_ = true;
    purpose_ = Purpose::None;
    pending_save_ = false;
    pending_save_record_.clear();
    clear_input_state();
}
