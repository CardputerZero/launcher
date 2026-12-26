/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_input_model.h"
#include "zclaw_key_event_adapter.h"
#include "zclaw_key_router.h"

#include "cp0_keyboard_navigation_contract.h"
#include "keyboard_input.h"

#include <linux/input.h>

#include <string>

TEST_CASE("zclaw input routing")
{
    using zclaw::InputMode;
    using zclaw::InputSubmissionAction;
    CHECK(!zclaw::input_is_single_line(InputMode::Chat));
    CHECK(!zclaw::input_is_single_line(InputMode::SetupEdit));
    CHECK(!zclaw::input_is_single_line(InputMode::SetupUriEdit));
    CHECK(!zclaw::input_is_single_line(InputMode::ProviderEdit));
    CHECK(!zclaw::input_is_single_line(InputMode::ProviderUriEdit));
    CHECK(zclaw::input_is_single_line(InputMode::PairingCode));
    CHECK(!zclaw::input_saves_on_close(InputMode::Chat));
    CHECK(zclaw::input_saves_on_close(InputMode::SetupEdit));
    CHECK(zclaw::input_saves_on_close(InputMode::SetupUriEdit));
    CHECK(zclaw::input_saves_on_close(InputMode::ProviderEdit));
    CHECK(zclaw::input_saves_on_close(InputMode::ProviderUriEdit));
    CHECK(!zclaw::input_saves_on_close(InputMode::PairingCode));
    zclaw::InputSubmission submission =
        zclaw::input_submission(InputMode::Chat, "hello");
    CHECK(submission.action == InputSubmissionAction::SendChat);
    CHECK(submission.value == "hello");
    CHECK(zclaw::input_submission(InputMode::Chat, "").action ==
           InputSubmissionAction::None);
    CHECK(zclaw::input_submission(InputMode::PairingCode, "1234").action ==
           InputSubmissionAction::StartPairing);
    CHECK(zclaw::input_submission(InputMode::PairingCode, "").action ==
           InputSubmissionAction::None);
    CHECK(zclaw::input_submission(InputMode::SetupEdit, "").action ==
           InputSubmissionAction::ApplySetupEdit);
    CHECK(zclaw::input_submission(InputMode::SetupUriEdit, "").action ==
           InputSubmissionAction::ApplySetupEdit);
    CHECK(zclaw::input_submission(InputMode::ProviderEdit, "").action ==
           InputSubmissionAction::ApplyProviderEdit);
    CHECK(zclaw::input_submission(InputMode::ProviderUriEdit, "").action ==
           InputSubmissionAction::ApplyProviderEdit);

    using zclaw::Key;
    using zclaw::KeyActionType;
    using zclaw::KeyEvent;
    using zclaw::KeyPhase;
    using zclaw::KeyRouteContext;
    using zclaw::StartupState;

    KeyEvent adapted = zclaw::adapt_key_event(
        KEY_ENTER, KBD_KEY_PRESSED, KBD_MOD_SHIFT, "\n");
    CHECK(adapted.key == Key::Enter);
    CHECK(adapted.phase == KeyPhase::Pressed);
    CHECK((adapted.shift && adapted.text == "\n"));
    adapted = zclaw::adapt_key_event(
        KEY_BACKSPACE, KBD_KEY_REPEATED, 0, nullptr);
    CHECK(adapted.key == Key::Backspace);
    CHECK(adapted.phase == KeyPhase::Repeated);
    CHECK((!adapted.shift && adapted.text.empty()));
    adapted = zclaw::adapt_key_event(KEY_ESC, KBD_KEY_RELEASED, 0, "");
    CHECK((adapted.key == Key::Escape && adapted.phase == KeyPhase::Released));
    adapted = zclaw::adapt_key_event(KEY_KPENTER, KBD_KEY_RELEASED, 0, "");
    CHECK((adapted.key == Key::Enter && adapted.phase == KeyPhase::Released));
    adapted = zclaw::adapt_key_event(KEY_PAGEUP, KBD_KEY_RELEASED, 0, "");
    CHECK((adapted.key == Key::PageUp && adapted.phase == KeyPhase::Released));
    adapted = zclaw::adapt_key_event(KEY_PAGEDOWN, KBD_KEY_RELEASED, 0, "");
    CHECK((adapted.key == Key::PageDown && adapted.phase == KeyPhase::Released));
#ifdef KEY_F1
    adapted = zclaw::adapt_key_event(KEY_F1, KBD_KEY_RELEASED, 0, "");
    CHECK((adapted.key == Key::Help && adapted.phase == KeyPhase::Released));
#endif
#ifdef KEY_HELP
    adapted = zclaw::adapt_key_event(KEY_HELP, KBD_KEY_RELEASED, 0, "");
    CHECK((adapted.key == Key::Help && adapted.phase == KeyPhase::Released));
#endif
    adapted = zclaw::adapt_key_event(KEY_RESERVED, 99, KBD_MOD_CTRL, "x");
    CHECK((adapted.key == Key::Other && adapted.phase == KeyPhase::Unknown));
    CHECK((!adapted.shift && adapted.text == "x"));

    CHECK(cp0_keyboard_semantic_key(KEY_F, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_UP);
    CHECK(cp0_keyboard_semantic_key(KEY_X, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_DOWN);
    CHECK(cp0_keyboard_semantic_key(KEY_Z, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_LEFT);
    CHECK(cp0_keyboard_semantic_key(KEY_C, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_RIGHT);
    CHECK(cp0_keyboard_semantic_key(KEY_F, KBD_INPUT_CONTEXT_TEXT) == KEY_F);
    adapted = zclaw::adapt_key_event(
        cp0_keyboard_semantic_key(KEY_F, KBD_INPUT_CONTEXT_NAVIGATION),
        KBD_KEY_RELEASED, 0, "");
    CHECK(adapted.key == Key::Up);
    adapted = zclaw::adapt_key_event(KEY_F, KBD_KEY_PRESSED, 0, "f");
    CHECK((adapted.key == Key::F && adapted.text == "f"));

    const auto routed = [](const KeyRouteContext &context, KeyPhase phase,
                           Key key, bool shift = false,
                           const std::string &text = std::string()) {
        return zclaw::route_key(context, KeyEvent{phase, key, shift, text});
    };

    KeyRouteContext context;
    CHECK(routed(context, KeyPhase::Released, Key::Enter).type ==
           KeyActionType::None);
    context.startup = StartupState::Offline;
    CHECK(routed(context, KeyPhase::Pressed, Key::Enter).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::Enter).type ==
           KeyActionType::Quit);

    context.startup = StartupState::Ready;
    context.input_open = true;
    zclaw::KeyAction action =
        routed(context, KeyPhase::Pressed, Key::Other, false, "hello");
    CHECK((action.type == KeyActionType::InputInsertText &&
           action.text == "hello"));
    action = routed(context, KeyPhase::Pressed, Key::F, false, "f");
    CHECK((action.type == KeyActionType::InputInsertText && action.text == "f"));
    action = routed(context, KeyPhase::Pressed, Key::Z, false, "z");
    CHECK((action.type == KeyActionType::InputInsertText && action.text == "z"));
    CHECK(routed(context, KeyPhase::Repeated, Key::Backspace).type ==
           KeyActionType::InputEraseBefore);
    CHECK(routed(context, KeyPhase::Pressed, Key::Delete).type ==
           KeyActionType::InputEraseAfter);
    CHECK(routed(context, KeyPhase::Pressed, Key::Left).type ==
           KeyActionType::InputMoveLeft);
    CHECK(routed(context, KeyPhase::Pressed, Key::Right).type ==
           KeyActionType::InputMoveRight);
    CHECK(routed(context, KeyPhase::Pressed, Key::Up).type ==
           KeyActionType::InputMoveUp);
    CHECK(routed(context, KeyPhase::Pressed, Key::Down).type ==
           KeyActionType::InputMoveDown);
    CHECK(routed(context, KeyPhase::Pressed, Key::Enter, true).type ==
           KeyActionType::InputInsertNewline);
    CHECK(routed(context, KeyPhase::Pressed, Key::Enter).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Pressed, Key::Other, false, "\n").type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::InputClose);
    CHECK(routed(context, KeyPhase::Released, Key::Enter).type ==
           KeyActionType::InputSubmit);
    CHECK(routed(context, KeyPhase::Released, Key::Tab).type ==
           KeyActionType::InputInsertNewline);
    context.input_mode = InputMode::SetupEdit;
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::InputSubmit);
    CHECK(routed(context, KeyPhase::Released, Key::Tab).type ==
           KeyActionType::InputInsertNewline);
    context.input_mode = InputMode::SetupUriEdit;
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::InputSubmit);
    context.input_mode = InputMode::ProviderEdit;
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::InputSubmit);
    CHECK(routed(context, KeyPhase::Released, Key::Tab).type ==
           KeyActionType::InputInsertNewline);
    context.input_mode = InputMode::PairingCode;
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::InputClose);
    CHECK(routed(context, KeyPhase::Released, Key::Tab).type ==
           KeyActionType::InputToggleSecretVisibility);
    context.input_mode = InputMode::ProviderUriEdit;
    CHECK(routed(context, KeyPhase::Released, Key::Tab).type ==
           KeyActionType::InputInsertNewline);
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::InputSubmit);
    CHECK(routed(context, KeyPhase::Released, Key::Enter, true).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::Down).type ==
           KeyActionType::None);

    context.input_open = false;
    context.approval_pending = true;
    CHECK(routed(context, KeyPhase::Released, Key::Left).type ==
           KeyActionType::ApprovalMoveLeft);
    CHECK(routed(context, KeyPhase::Released, Key::Right).type ==
           KeyActionType::ApprovalMoveRight);
    CHECK(routed(context, KeyPhase::Released, Key::Z).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::C).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::Enter).type ==
           KeyActionType::ApprovalSubmitSelected);
    CHECK(routed(context, KeyPhase::Released, Key::Y).type ==
           KeyActionType::ApprovalApprove);
    CHECK(routed(context, KeyPhase::Released, Key::A).type ==
           KeyActionType::ApprovalAlways);
    CHECK(routed(context, KeyPhase::Released, Key::N).type ==
           KeyActionType::ApprovalDeny);
    CHECK(routed(context, KeyPhase::Released, Key::Tab).type ==
           KeyActionType::None);

    context.approval_pending = false;
    context.settings_open = true;
    context.setup_in_flight = true;
    CHECK(routed(context, KeyPhase::Released, Key::Tab).type ==
           KeyActionType::None);
    context.setup_in_flight = false;
    context.setup_retry_pending = true;
    CHECK(routed(context, KeyPhase::Released, Key::Enter).type ==
           KeyActionType::SetupRetryActivate);
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::SetupRetryDismiss);
    CHECK(routed(context, KeyPhase::Released, Key::Backspace).type ==
           KeyActionType::SetupRetryDismiss);
    CHECK(routed(context, KeyPhase::Released, Key::Left).type ==
           KeyActionType::SetupRetryMoveLeft);
    CHECK(routed(context, KeyPhase::Released, Key::Right).type ==
           KeyActionType::SetupRetryMoveRight);
    CHECK(routed(context, KeyPhase::Released, Key::Tab).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::Up).type ==
           KeyActionType::None);
    context.setup_retry_pending = false;
    CHECK(routed(context, KeyPhase::Released, Key::Tab).type ==
           KeyActionType::ToggleSettings);
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::SettingsBack);
    CHECK(routed(context, KeyPhase::Released, Key::Backspace).type ==
           KeyActionType::SettingsBack);
    CHECK(routed(context, KeyPhase::Released, Key::Enter).type ==
           KeyActionType::SettingsActivate);
    CHECK(routed(context, KeyPhase::Released, Key::Up).type ==
           KeyActionType::SettingsMoveUp);
    CHECK(routed(context, KeyPhase::Released, Key::Down).type ==
           KeyActionType::SettingsMoveDown);
    CHECK(routed(context, KeyPhase::Released, Key::F).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::X).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::Delete).type ==
           KeyActionType::None);
    context.settings_view = zclaw::SettingsView::ProviderDetail;
    CHECK(routed(context, KeyPhase::Released, Key::Delete).type ==
           KeyActionType::SettingsDeleteProvider);

    context.settings_open = false;
    CHECK(routed(context, KeyPhase::Released, Key::Help).type ==
           KeyActionType::ToggleHelp);
    context.help_visible = true;
    CHECK(routed(context, KeyPhase::Released, Key::Help).type ==
           KeyActionType::ToggleHelp);
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::ToggleHelp);
    CHECK(routed(context, KeyPhase::Released, Key::Up).type ==
           KeyActionType::ChatScrollUp);
    CHECK(routed(context, KeyPhase::Repeated, Key::Down).type ==
           KeyActionType::ChatScrollDown);
    CHECK(routed(context, KeyPhase::Released, Key::F).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Repeated, Key::X).type ==
           KeyActionType::None);
    context.help_visible = false;
    CHECK(routed(context, KeyPhase::Unknown, Key::Enter).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Pressed, Key::Enter).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Pressed, Key::Up).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Repeated, Key::Up).type ==
           KeyActionType::ChatScrollUp);
    CHECK(routed(context, KeyPhase::Repeated, Key::Down).type ==
           KeyActionType::ChatScrollDown);
    CHECK(routed(context, KeyPhase::Repeated, Key::F).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Repeated, Key::X).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::Up).type ==
           KeyActionType::ChatScrollUp);
    CHECK(routed(context, KeyPhase::Released, Key::Down).type ==
           KeyActionType::ChatScrollDown);
    CHECK(routed(context, KeyPhase::Released, Key::F).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::X).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::PageUp).type ==
           KeyActionType::ChatPageUp);
    CHECK(routed(context, KeyPhase::Released, Key::PageDown).type ==
           KeyActionType::ChatPageDown);
    CHECK(routed(context, KeyPhase::Released, Key::Enter).type ==
           KeyActionType::ChatOpenInput);
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::None);

    context.help_visible = true;
    CHECK(routed(context, KeyPhase::Released, Key::Help).type ==
           KeyActionType::ToggleHelp);
    CHECK(routed(context, KeyPhase::Released, Key::Escape).type ==
           KeyActionType::ToggleHelp);
    CHECK(routed(context, KeyPhase::Released, Key::Backspace).type ==
           KeyActionType::ToggleHelp);
    CHECK(routed(context, KeyPhase::Released, Key::Up).type ==
           KeyActionType::ChatScrollUp);
    CHECK(routed(context, KeyPhase::Released, Key::Down).type ==
           KeyActionType::ChatScrollDown);
    CHECK(routed(context, KeyPhase::Released, Key::F).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::X).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Released, Key::PageUp).type ==
           KeyActionType::ChatPageUp);
    CHECK(routed(context, KeyPhase::Released, Key::PageDown).type ==
           KeyActionType::ChatPageDown);
    CHECK(routed(context, KeyPhase::Released, Key::Enter).type ==
           KeyActionType::None);
    CHECK(routed(context, KeyPhase::Repeated, Key::Up).type ==
           KeyActionType::ChatScrollUp);
    CHECK(routed(context, KeyPhase::Repeated, Key::Down).type ==
           KeyActionType::ChatScrollDown);
    context.help_visible = false;
    CHECK(routed(context, KeyPhase::Released, Key::Help).type ==
           KeyActionType::ToggleHelp);

    context.input_open = true;
    CHECK(routed(context, KeyPhase::Released, Key::Help).type ==
           KeyActionType::ToggleHelp);
    context.input_open = false;
    context.settings_open = true;
    CHECK(routed(context, KeyPhase::Released, Key::Help).type ==
           KeyActionType::ToggleHelp);
    context.settings_open = false;
}
