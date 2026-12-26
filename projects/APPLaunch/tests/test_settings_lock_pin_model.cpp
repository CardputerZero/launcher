/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/settings/settings_lock_pin_model.hpp"
#include "../main/ui/model/lockscreen_pin.hpp"

#include <cstring>
#include <string>

namespace {

void type_digits(LockPinSettingsModel &model, const char *digits)
{
    for (size_t index = 0; digits[index]; ++index) {
        CHECK(model.input_digit(digits[index]));
    }
}

} // namespace

TEST_CASE("LockPinSettingsModel lock PIN settings flow")
{
    using Step = LockPinSettingsModel::Step;
    using Purpose = LockPinSettingsModel::Purpose;

    LockPinSettingsModel model;
    CHECK(model.step() == Step::Loading);
    CHECK(std::strcmp(model.prompt(), "") == 0);
    CHECK(!model.enabled());
    CHECK(!model.input_active());

    model.finish_load(false, "");
    CHECK(model.step() == Step::LoadFailed);
    CHECK(std::strcmp(model.prompt(), "") == 0);
    CHECK(model.status_error());
    CHECK(!model.enabled());
    model.begin_load();
    CHECK(model.step() == Step::Loading);

    model.finish_load(true, "");
    CHECK(model.step() == Step::Menu);
    CHECK(std::strcmp(model.prompt(), "") == 0);
    CHECK(!model.enabled());
    CHECK(!model.has_invalid_record());
    CHECK(!model.select_change());
    CHECK(!model.select_disable());
    CHECK(!model.input_digit('1'));
    CHECK(!model.backspace());
    CHECK(!model.cancel_input());

    CHECK(model.select_set());
    CHECK(model.step() == Step::EnterNew);
    CHECK(std::strcmp(model.prompt(), "Enter new PIN (6 digits)") == 0);
    CHECK(model.purpose() == Purpose::Enable);
    CHECK(model.input_active());
    CHECK(model.mask() == "______");
    CHECK(!model.input_digit('a'));
    CHECK(!model.input_digit('/'));
    type_digits(model, "12345");
    CHECK(model.draft_size() == 5);
    CHECK(model.mask() == "*****_");
    CHECK(model.backspace());
    CHECK(model.draft_size() == 4);
    CHECK(model.mask() == "****__");
    type_digits(model, "56");
    CHECK(model.step() == Step::ConfirmNew);
    CHECK(std::strcmp(model.prompt(), "Confirm new PIN") == 0);
    CHECK(model.draft_size() == 0);
    CHECK(model.mask() == "______");

    type_digits(model, "123450");
    CHECK(model.step() == Step::EnterNew);
    CHECK(model.status_error());
    CHECK(!model.status().empty());

    type_digits(model, "654321");
    CHECK(model.step() == Step::ConfirmNew);
    CHECK(!model.status_error());
    type_digits(model, "654321");
    CHECK(model.step() == Step::Saving);
    CHECK(std::strcmp(model.prompt(), "") == 0);
    std::string saved_record;
    CHECK(model.take_save_request(saved_record));
    CHECK(lockscreen_pin::record_valid(saved_record));
    CHECK(lockscreen_pin::verify_pin(saved_record, "654321"));
    CHECK(!model.take_save_request(saved_record));

    model.finish_save(false);
    CHECK(model.step() == Step::Menu);
    CHECK(!model.enabled());
    CHECK(model.status_error());

    CHECK(model.select_set());
    type_digits(model, "654321");
    type_digits(model, "654321");
    CHECK(model.step() == Step::Saving);
    CHECK(model.take_save_request(saved_record));
    CHECK(lockscreen_pin::verify_pin(saved_record, "654321"));
    model.finish_save(true);
    CHECK(model.step() == Step::Menu);
    CHECK(model.enabled());
    CHECK(!model.status_error());
    const std::string current_record = saved_record;

    CHECK(!model.select_set());
    CHECK(model.select_change());
    CHECK(model.step() == Step::EnterCurrent);
    CHECK(std::strcmp(model.prompt(), "Enter current PIN") == 0);
    CHECK(model.purpose() == Purpose::Change);
    type_digits(model, "000000");
    CHECK(model.step() == Step::EnterCurrent);
    CHECK(model.status_error());
    CHECK(model.draft_size() == 0);
    std::string no_save;
    CHECK(!model.take_save_request(no_save));
    CHECK(model.cancel_input());
    CHECK(model.step() == Step::Menu);
    CHECK(model.purpose() == Purpose::None);

    CHECK(model.select_change());
    type_digits(model, "654321");
    CHECK(model.step() == Step::EnterNew);
    type_digits(model, "111222");
    CHECK(model.step() == Step::ConfirmNew);
    type_digits(model, "111222");
    CHECK(model.step() == Step::Saving);
    CHECK(model.take_save_request(saved_record));
    CHECK(lockscreen_pin::verify_pin(saved_record, "111222"));
    CHECK(!lockscreen_pin::verify_pin(saved_record, "654321"));
    CHECK(saved_record != current_record);
    model.finish_save(true);
    CHECK(model.enabled());
    CHECK(model.step() == Step::Menu);

    CHECK(model.select_disable());
    CHECK(model.step() == Step::EnterCurrent);
    CHECK(model.purpose() == Purpose::Disable);
    type_digits(model, "654321");
    CHECK(model.step() == Step::EnterCurrent);
    CHECK(model.status_error());
    type_digits(model, "111222");
    CHECK(model.step() == Step::Saving);
    saved_record = "not-empty";
    CHECK(model.take_save_request(saved_record));
    CHECK(saved_record.empty());
    model.finish_save(true);
    CHECK(model.step() == Step::Menu);
    CHECK(!model.enabled());
    CHECK(!model.status_error());
    CHECK(!model.has_invalid_record());

    uint8_t salt[lockscreen_pin::kSaltBytes] = {};
    salt[0] = 7;
    const std::string valid_record = lockscreen_pin::make_record("246810", salt);
    CHECK(lockscreen_pin::record_valid(valid_record));

    model.begin_load();
    model.finish_load(true, valid_record);
    CHECK(model.enabled());
    CHECK(!model.has_invalid_record());
    CHECK(model.step() == Step::Menu);

    model.begin_load();
    model.finish_load(true, "garbage");
    CHECK(!model.enabled());
    CHECK(model.has_invalid_record());
    CHECK(model.step() == Step::Menu);
    CHECK(model.status_error());
    CHECK(model.status() == "Invalid PIN setting; turned off");
    CHECK(model.select_set());
    CHECK(!model.has_invalid_record());
    CHECK(!model.status_error());
    CHECK(model.status().empty());
    CHECK(model.cancel_input());
    CHECK(model.step() == Step::Menu);

    model.begin_load();
    model.finish_load(true, "");
    CHECK(!model.enabled());
    CHECK(!model.has_invalid_record());

    LockPinSettingsModel failing_maker([](const std::string &, std::string &) { return false; });
    failing_maker.finish_load(true, "");
    CHECK(failing_maker.select_set());
    type_digits(failing_maker, "135790");
    type_digits(failing_maker, "135790");
    CHECK(failing_maker.step() == Step::Menu);
    CHECK(!failing_maker.enabled());
    CHECK(failing_maker.status_error());
    CHECK(!failing_maker.take_save_request(no_save));

    failing_maker.begin_load();
    failing_maker.finish_load(true, valid_record);
    CHECK(failing_maker.enabled());
    CHECK(failing_maker.select_change());
    type_digits(failing_maker, "246810");
    type_digits(failing_maker, "555555");
    type_digits(failing_maker, "555555");
    CHECK(failing_maker.step() == Step::Menu);
    CHECK(failing_maker.status_error());
    CHECK(!failing_maker.take_save_request(no_save));
    CHECK(failing_maker.enabled());
    CHECK(failing_maker.select_disable());
    type_digits(failing_maker, "246810");
    CHECK(failing_maker.step() == Step::Saving);
    CHECK(failing_maker.take_save_request(saved_record));
    CHECK(saved_record.empty());
    failing_maker.finish_save(false);
    CHECK(failing_maker.enabled());
    CHECK(failing_maker.status_error());

    LockPinSettingsModel timeout_model;
    timeout_model.finish_load(true, "");
    CHECK(timeout_model.select_set());
    type_digits(timeout_model, "123456");
    type_digits(timeout_model, "123456");
    CHECK(timeout_model.step() == Step::Saving);
    CHECK(timeout_model.take_save_request(no_save));
    timeout_model.finish_save_timeout();
    CHECK(timeout_model.step() == Step::Menu);
    CHECK(!timeout_model.enabled());
    CHECK(timeout_model.status_error());
    CHECK(timeout_model.status() == "Lock PIN save result unknown");
    CHECK(!timeout_model.take_save_request(no_save));
    timeout_model.finish_save_timeout();
}
