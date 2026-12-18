/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/settings/settings_lock_pin_model.hpp"
#include "../main/ui/model/lockscreen_pin.hpp"

#include <cassert>
#include <cstring>
#include <string>

namespace {

void type_digits(LockPinSettingsModel &model, const char *digits)
{
    for (size_t index = 0; digits[index]; ++index) {
        assert(model.input_digit(digits[index]));
    }
}

} // namespace

int main()
{
    using Step = LockPinSettingsModel::Step;
    using Purpose = LockPinSettingsModel::Purpose;

    LockPinSettingsModel model;
    assert(model.step() == Step::Loading);
    assert(std::strcmp(model.prompt(), "") == 0);
    assert(!model.enabled());
    assert(!model.input_active());

    model.finish_load(false, "");
    assert(model.step() == Step::LoadFailed);
    assert(std::strcmp(model.prompt(), "") == 0);
    assert(model.status_error());
    assert(!model.enabled());
    model.begin_load();
    assert(model.step() == Step::Loading);

    model.finish_load(true, "");
    assert(model.step() == Step::Menu);
    assert(std::strcmp(model.prompt(), "") == 0);
    assert(!model.enabled());
    assert(!model.has_invalid_record());
    assert(!model.select_change());
    assert(!model.select_disable());
    assert(!model.input_digit('1'));
    assert(!model.backspace());
    assert(!model.cancel_input());

    assert(model.select_set());
    assert(model.step() == Step::EnterNew);
    assert(std::strcmp(model.prompt(), "Enter new PIN (6 digits)") == 0);
    assert(model.purpose() == Purpose::Enable);
    assert(model.input_active());
    assert(model.mask() == "______");
    assert(!model.input_digit('a'));
    assert(!model.input_digit('/'));
    type_digits(model, "12345");
    assert(model.draft_size() == 5);
    assert(model.mask() == "*****_");
    assert(model.backspace());
    assert(model.draft_size() == 4);
    assert(model.mask() == "****__");
    type_digits(model, "56");
    assert(model.step() == Step::ConfirmNew);
    assert(std::strcmp(model.prompt(), "Confirm new PIN") == 0);
    assert(model.draft_size() == 0);
    assert(model.mask() == "______");

    type_digits(model, "123450");
    assert(model.step() == Step::EnterNew);
    assert(model.status_error());
    assert(!model.status().empty());

    type_digits(model, "654321");
    assert(model.step() == Step::ConfirmNew);
    assert(!model.status_error());
    type_digits(model, "654321");
    assert(model.step() == Step::Saving);
    assert(std::strcmp(model.prompt(), "") == 0);
    std::string saved_record;
    assert(model.take_save_request(saved_record));
    assert(lockscreen_pin::record_valid(saved_record));
    assert(lockscreen_pin::verify_pin(saved_record, "654321"));
    assert(!model.take_save_request(saved_record));

    model.finish_save(false);
    assert(model.step() == Step::Menu);
    assert(!model.enabled());
    assert(model.status_error());

    assert(model.select_set());
    type_digits(model, "654321");
    type_digits(model, "654321");
    assert(model.step() == Step::Saving);
    assert(model.take_save_request(saved_record));
    assert(lockscreen_pin::verify_pin(saved_record, "654321"));
    model.finish_save(true);
    assert(model.step() == Step::Menu);
    assert(model.enabled());
    assert(!model.status_error());
    const std::string current_record = saved_record;

    assert(!model.select_set());
    assert(model.select_change());
    assert(model.step() == Step::EnterCurrent);
    assert(std::strcmp(model.prompt(), "Enter current PIN") == 0);
    assert(model.purpose() == Purpose::Change);
    type_digits(model, "000000");
    assert(model.step() == Step::EnterCurrent);
    assert(model.status_error());
    assert(model.draft_size() == 0);
    std::string no_save;
    assert(!model.take_save_request(no_save));
    assert(model.cancel_input());
    assert(model.step() == Step::Menu);
    assert(model.purpose() == Purpose::None);

    assert(model.select_change());
    type_digits(model, "654321");
    assert(model.step() == Step::EnterNew);
    type_digits(model, "111222");
    assert(model.step() == Step::ConfirmNew);
    type_digits(model, "111222");
    assert(model.step() == Step::Saving);
    assert(model.take_save_request(saved_record));
    assert(lockscreen_pin::verify_pin(saved_record, "111222"));
    assert(!lockscreen_pin::verify_pin(saved_record, "654321"));
    assert(saved_record != current_record);
    model.finish_save(true);
    assert(model.enabled());
    assert(model.step() == Step::Menu);

    assert(model.select_disable());
    assert(model.step() == Step::EnterCurrent);
    assert(model.purpose() == Purpose::Disable);
    type_digits(model, "654321");
    assert(model.step() == Step::EnterCurrent);
    assert(model.status_error());
    type_digits(model, "111222");
    assert(model.step() == Step::Saving);
    saved_record = "not-empty";
    assert(model.take_save_request(saved_record));
    assert(saved_record.empty());
    model.finish_save(true);
    assert(model.step() == Step::Menu);
    assert(!model.enabled());
    assert(!model.status_error());
    assert(!model.has_invalid_record());

    uint8_t salt[lockscreen_pin::kSaltBytes] = {};
    salt[0] = 7;
    const std::string valid_record = lockscreen_pin::make_record("246810", salt);
    assert(lockscreen_pin::record_valid(valid_record));

    model.begin_load();
    model.finish_load(true, valid_record);
    assert(model.enabled());
    assert(!model.has_invalid_record());
    assert(model.step() == Step::Menu);

    model.begin_load();
    model.finish_load(true, "garbage");
    assert(!model.enabled());
    assert(model.has_invalid_record());
    assert(model.step() == Step::Menu);
    assert(model.status_error());
    assert(model.status() == "Invalid PIN setting; turned off");
    assert(model.select_set());
    assert(!model.has_invalid_record());
    assert(!model.status_error());
    assert(model.status().empty());
    assert(model.cancel_input());
    assert(model.step() == Step::Menu);

    model.begin_load();
    model.finish_load(true, "");
    assert(!model.enabled());
    assert(!model.has_invalid_record());

    LockPinSettingsModel failing_maker([](const std::string &, std::string &) { return false; });
    failing_maker.finish_load(true, "");
    assert(failing_maker.select_set());
    type_digits(failing_maker, "135790");
    type_digits(failing_maker, "135790");
    assert(failing_maker.step() == Step::Menu);
    assert(!failing_maker.enabled());
    assert(failing_maker.status_error());
    assert(!failing_maker.take_save_request(no_save));

    failing_maker.begin_load();
    failing_maker.finish_load(true, valid_record);
    assert(failing_maker.enabled());
    assert(failing_maker.select_change());
    type_digits(failing_maker, "246810");
    type_digits(failing_maker, "555555");
    type_digits(failing_maker, "555555");
    assert(failing_maker.step() == Step::Menu);
    assert(failing_maker.status_error());
    assert(!failing_maker.take_save_request(no_save));
    assert(failing_maker.enabled());
    assert(failing_maker.select_disable());
    type_digits(failing_maker, "246810");
    assert(failing_maker.step() == Step::Saving);
    assert(failing_maker.take_save_request(saved_record));
    assert(saved_record.empty());
    failing_maker.finish_save(false);
    assert(failing_maker.enabled());
    assert(failing_maker.status_error());

    LockPinSettingsModel timeout_model;
    timeout_model.finish_load(true, "");
    assert(timeout_model.select_set());
    type_digits(timeout_model, "123456");
    type_digits(timeout_model, "123456");
    assert(timeout_model.step() == Step::Saving);
    assert(timeout_model.take_save_request(no_save));
    timeout_model.finish_save_timeout();
    assert(timeout_model.step() == Step::Menu);
    assert(!timeout_model.enabled());
    assert(timeout_model.status_error());
    assert(timeout_model.status() == "Lock PIN save result unknown");
    assert(!timeout_model.take_save_request(no_save));
    timeout_model.finish_save_timeout();
    return 0;
}
