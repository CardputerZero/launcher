# 07 - 入力システムとキー割り当て

この章では、APPLaunch のキーボード入力スレッド、`key_item` イベント構造、LVGL イベント配送、ホーム画面と組み込みページのキー割り当て、ターミナル入力のエスケープ、デバッグ時の注意点を説明します。主なソースファイルは `ext_components/cp0_lvgl/include/keyboard_input.h`、`projects/APPLaunch/main/ui/ui.h`、`ext_components/cp0_lvgl/src/cp0/cp0_lvgl_keyboard.c`、`ext_components/cp0_lvgl/src/sdl/sdl_lvgl_keyboard.c`、`projects/APPLaunch/main/ui/ui_launch_page_input.cpp`、`projects/APPLaunch/main/ui/page_app/*.hpp` です。

## 1. 入力システムの概要

APPLaunch には 2 つの入力経路があります。

1. カスタム `LV_EVENT_KEYBOARD`: 完全な `struct key_item` を運び、多くのページが直接これを監視します。
2. LVGL indev key: `cp0_keypad_read_cb()` は evdev キーを `LV_KEY_*` にも変換し、LVGL の group/focus 機構で使えるようにします。

データフロー:

```text
Physical keyboard / SDL keyboard
        |
        v
libinput / SDL keyboard backend
        |
        v
keyboard_read_thread()
        |
        v
enqueue_key(struct key_item)
        |
        v
keyboard_queue + keyboard_mutex
        |
        v
cp0_keypad_read_cb()
        |
        +-- lv_obj_send_event(lv_screen_active(), LV_EVENT_KEYBOARD, key_item)
        +-- registered global key handler(key_item)
        +-- data->key = lvgl_key_from_evdev(semantic_key, builtin)
```

`LV_EVENT_KEYBOARD` は CP0 の共有カスタムイベントです。デバイス側の
`cp0_lvgl_keyboard.c` または SDL 側の `sdl_lvgl_keyboard.c` が初期化時に
登録します。APPLaunch の `main.cpp` は再登録しません。

```cpp
if (LV_EVENT_KEYBOARD == 0)
    LV_EVENT_KEYBOARD = lv_event_register_id();
```

## 2. `key_item` データ構造

`ext_components/cp0_lvgl/include/keyboard_input.h` は入力イベントを定義します。

```c
struct key_item {
    uint32_t key_code;      // Linux evdev key code
    uint32_t keysym;        // primary XKB keysym
    uint32_t codepoint;     // Unicode code point, 0 if there is no character
    uint32_t mods;          // KBD_MOD_* modifier bitmap
    int      key_state;     // 0=released, 1=pressed, 2=repeat
    char     sym_name[65];  // XKB keysym name
    char     utf8[16];      // UTF-8 character
    char     flage;
    uint32_t semantic_key;
    cp0_keyboard_input_context_t input_context;
    bool     builtin;
    STAILQ_ENTRY(key_item) entries;
};
```

定数:

| Constant | 値/意味 |
| --- | --- |
| `KBD_KEY_RELEASED` | `0`、リリース |
| `KBD_KEY_PRESSED` | `1`、押下 |
| `KBD_KEY_REPEATED` | `2`、長押しリピート |
| `KBD_MOD_SHIFT` | Shift 修飾子 |
| `KBD_MOD_CTRL` | Ctrl 修飾子 |
| `KBD_MOD_ALT` | Alt 修飾子 |
| `KBD_MOD_LOGO` | Logo 修飾子 |
| `KBD_MOD_CAPS` | CapsLock 状態 |
| `KBD_MOD_NUM` | NumLock 状態 |

ページは物理キー判定に `key_code` を使うことも、テキスト入力の読み取りに `utf8` / `codepoint` を使うこともできます。

## 3. イベント参照と所有権

`main/ui/ui.h` は現在 `launcher_ui::events::keyboard_item`、`keyboard_key`、`keyboard_state`、`is_key_pressed`、`is_key_released` を提供します。旧大文字マクロは現在の API ではありません。`is_key_pressed` は repeat (`state > 0`) も含み、単発の押下は `KBD_KEY_PRESSED` で判定します。

フォーカス移動・決定・取消には `LV_EVENT_KEY` と `lv_event_get_key()` を使い、文字入力・物理キー・修飾キー・repeat にはカスタムイベントを使います。keyboard helper の前にイベント型を確認します：

```cpp
static void on_keyboard(lv_event_t *event)
{
    if (!event || lv_event_get_code(event) !=
            static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD)) return;
    const auto *item = launcher_ui::events::keyboard_item(event);
    if (!item || item->key_state != KBD_KEY_PRESSED) return;
    // Copy fields before scheduling any asynchronous work.
}
```

`key_item` は dispatcher が所有し、同期 callback 後に解放します。非同期処理には値をコピーします。カスタム配送の後に native 配送があり、`lv_event_stop_processing()` は後者を抑止しません。文字入力時は context と `cp0_keyboard_set_lvgl_keypad_intercept(1)` の状態を保存・復元し、画面破棄前に callback を解除します。

## 4. デバイス側入力スレッド

デバイス実装は `ext_components/cp0_lvgl/src/cp0/cp0_lvgl_keyboard.c` にあります。

### 4.1 初期化

`init_input()` は 3 つの処理を行います。

```c
if (LV_EVENT_KEYBOARD == 0)
    LV_EVENT_KEYBOARD = lv_event_register_id();

pthread_create(&keyboard_read_thread_id, NULL,
               keyboard_read_thread, (void *)keyboard_device);

cp0_create_lvgl_input_devices();
```

内蔵キーボードデバイスは次の順で解決します。

1. 空でない `APPLAUNCH_LINUX_KEYBOARD_DEVICE`。
2. 空でない `LV_LINUX_KEYBOARD_DEVICE`。
3. 存在する候補ノードの先頭（I2C 優先、SPI フォールバック）:

```text
/dev/input/by-path/platform-3f804000.i2c-event
/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event
```

空の環境変数は未設定として扱います。`cp0_file_path("keyboard_device")` と外部アプリランナーも同じ解決を使い、候補が無い場合は従来の I2C パスを返します。I2C が拒否されている場合は拒否されていない最初の候補を返し（すべて拒否された場合は最初の候補）、残りの処理は同じです。起動時にどちらの候補も無くても、スレッドは libinput をすぐ開始し（外付けキーボードが有効、または内蔵ノードの復旧が必要なときは udev monitor も開始）、2 秒ごとに候補を再確認して見つかった時点で内蔵ノードを追加します。`external_keyboard` が有効なら、内蔵ノードが無くても外付けキーボードは妨げられません。子プロセスへエクスポートされるのは明示的に設定された環境変数の上書きだけです。自動で解決された内蔵パス（起動時または後から現れたもの）は環境変数へ書き戻されません。プロセス内では `cp0_file_path("keyboard_device")`（呼び出しごとに再解決）を使うか、デバイスを明示的に指定してください。libinput がキーボードではないと判定した候補や追加できない候補は、再試行されるまでこれらの解決処理でスキップされます。内蔵候補の追加に失敗した場合はキャッシュしているイベント名（例: `event3`）もクリアするため、外付けキーボードが無効のときに同じイベント番号を再利用した別のキーボードが内蔵として誤認されることはなく、本物の内蔵キーボードはハードウェアパスのマーカーや明示的な再試行で引き続き認識できます。明示的な `/dev/input/eventN` 上書きでは選択したデバイスの sysfs ハードウェア親パスも記録するため、そのデバイスが外れた後に同じ `eventN` を再利用した別のキーボードは内蔵として扱われず、元のハードウェアが戻ったときにカーネルが新しい `inputN` を割り当てても、親ハードウェアパスが安定している I2C/SPI 内蔵キーボードなら再び認識されます。USB / Bluetooth HID のインスタンス番号は再接続で変わる可能性があるため、その場合は再起動または外付けキーボードスイッチが必要になることがあります。起動時に明示的な `/dev/input/eventN` ノードが存在しない場合、後から採用されるのはハードウェアパスが既知の I2C/SPI 内蔵キーボードと一致するデバイスだけです。同じイベント番号を再利用した USB / Bluetooth キーボードは内蔵として扱われず（外付けキーボードが無効なら無視されます）。

この設定が指すのは内蔵キーボードです。外付け USB / Bluetooth キーボードは既定で無効です。`external_keyboard` が存在しないか `0` のとき、キーボードスレッドは内蔵キーボードだけを開き、外付けキーボードの列挙も抜き差しイベントも受け付けません。Settings → Keyboard → External を有効にすると、約 0.5 秒以内に udev monitor を起動し、接続済みの外付けキーボードを列挙して以降の抜き差しも処理します。無効にすると外付けキーボードを外し、キューに残った外付けキーのイベントを破棄し、押しっぱなしのキー状態をリセットします。内蔵キーボードはこのスイッチの影響を受けません。初回起動の LaunchWizard もこのスイッチに従うため、Settings で有効にするまで外付けキーボードは無効です。SDL シミュレーターのホストキーボードはこのスイッチの対象外です。

TCA8418 のカスタムキー表、Fn 状態、F/X/Z/C の方向別名は内蔵キーボードだけに適用されます。外付けキーボードは US の xkbcommon マッピングを使い、F/X/Z/C は文字のままです。非ターミナル外部アプリの実行中もキーボードスレッドはポーリングを続けますがキーは破棄します。内蔵・外付けキーボードの ESC は外部アプリの終了処理へ転送されます。外付けキーボードが有効なときは抜き差しも処理し、ランチャーに戻ったときにデバイスを開き直す必要はありません。`cp0_lvgl` を組み込んだアプリ（ZClaw など）は独自のキーボードバックエンドを起動し、同じ `external_keyboard` スイッチに従います。内蔵専用の F/X/Z/C ルールは同じで、ヘルプは F1 でも開けます。

### 4.2 読み取りとキュー投入

`keyboard_read_thread()` は libinput でキーボードイベントを監視し、xkbcommon で `keysym`、`codepoint`、`utf8` を生成し、timerfd でリピートイベントを生成します。

キュー投入関数 `enqueue_key()`:

```c
static void enqueue_key(const struct key_item *src) {
    struct key_item *elm = malloc(sizeof(*elm));
    *elm = *src;

    if (elm->key_code == KEY_ESC)
        cp0_esc_state_write(elm->key_state);

    if (LVGL_RUN_FLAGE) {
        pthread_mutex_lock(&keyboard_mutex);
        STAILQ_INSERT_TAIL(&keyboard_queue, elm, entries);
        pthread_mutex_unlock(&keyboard_mutex);
    } else {
        free(elm);
    }
}
```

主なグローバル状態:

| Variable | 意味 |
| --- | --- |
| `keyboard_queue` | LVGL が消費するのを待っている `key_item` イベントのキュー |
| `keyboard_mutex` | キューのロック |
| `cp0_esc_state_*` | 長押し戻り / プロセス kill ロジックで使用する ESC 原子状態 C ABI |
| `LVGL_RUN_FLAGE` | LVGL が入力を受け付けるかどうか。外部アプリ実行中は 0 にされる場合がある |
| `LV_EVENT_KEYBOARD` | カスタム LVGL イベント id |

### 4.3 キュー取り出しと配送

`cp0_keypad_read_cb()` はキューからイベントを取り出し、現在のアクティブ画面へ配送します。

```c
lv_obj_t *root = lv_screen_active();
if (root)
    lv_obj_send_event(root, (lv_event_code_t)LV_EVENT_KEYBOARD, elm);

ui_global_hint_on_key(elm);

const uint32_t semantic = elm->semantic_key ? elm->semantic_key : elm->key_code;
data->key = lvgl_key_from_evdev((uint16_t)semantic, elm->builtin);
if (data->key) {
    data->state = (lv_indev_state_t)elm->key_state;
    data->continue_reading = !STAILQ_EMPTY(&keyboard_queue);
}
free(elm);
```

注意: `elm` はコールバック復帰後に解放されるため、ページは `lv_event_get_param(e)` で返されたポインタを長期保存してはいけません。非同期利用が必要ならフィールドをコピーしてください。

## 5. evdev から LVGL キーへの変換

デキュー処理は semantic key を LVGL ナビゲーションキーへ変換します。

| evdev key | LVGL key |
| --- | --- |
| `KEY_UP` | `LV_KEY_UP` |
| `KEY_DOWN` | `LV_KEY_DOWN` |
| `KEY_LEFT` | `LV_KEY_LEFT` |
| `KEY_RIGHT` | `LV_KEY_RIGHT` |
| `KEY_ESC` | `LV_KEY_ESC` |
| `KEY_DELETE` | `LV_KEY_DEL` |
| `KEY_BACKSPACE` | `LV_KEY_BACKSPACE` |
| `KEY_ENTER` | `LV_KEY_ENTER` |
| `KEY_KPENTER` | `LV_KEY_ENTER` |
| `KEY_NEXT` | `LV_KEY_NEXT` |
| `KEY_PREVIOUS` | `LV_KEY_PREV` |
| `KEY_HOME` | `LV_KEY_HOME` |
| `KEY_END` | `LV_KEY_END` |
| `KEY_PAGEUP` | `KEY_PAGEUP`（そのまま返す） |
| `KEY_PAGEDOWN` | `KEY_PAGEDOWN`（そのまま返す） |
| `KEY_TAB` | `KEY_TAB`（そのまま返す） |

上記以外のキーは、内蔵キーボードでは元の evdev キーコードを返し、外付けキーボードでは 0 を返します。上記の明示的な `KEY_KPENTER` と `KEY_TAB` のマップは両方のキーボードに適用されます。外付けキーボードの文字・数字・記号はネイティブの LVGL キーパスへ届かず、内蔵キーボードの動作は変わりません。PageUp/PageDown は両方のキーボードでそのまま返し、静的情報ページを短押しでスクロールできるようにします。

ページが `LV_EVENT_KEYBOARD` を直接処理してナビゲーションする場合は、`semantic_key`（`key_code` へのフォールバック付き）を使います。物理キーの識別には `key_code`、内蔵キーボード専用のショートカットには `builtin` を使います。ページが LVGL のウィジェットフォーカス機構へ委譲する場合は、`data->key` に依存します。

`ext_components/cp0_lvgl/include/input_keys.h` は Linux では `<linux/input.h>` をインクルードし、非 Linux プラットフォームでは一般的な互換 `KEY_*` 定義を提供するため、SDL/デスクトップビルドでもページコードをコンパイルできます。

## 6. ホーム画面のキー割り当て

ホーム画面のキー処理は `UILaunchPage::handle_home_key()` にあります。LVGL C コールバックの入口は `projects/APPLaunch/main/ui/ui_launch_page_input.cpp` の `UILaunchPage::on_home_key()` です。

まず、CardputerZero でよく使う `F/X/Z/C` キーを矢印キーへ対応付けます。

```cpp
static uint32_t fzxc_to_arrow(uint32_t key)
{
    switch (key) {
    case KEY_F: return KEY_UP;
    case KEY_X: return KEY_DOWN;
    case KEY_Z: return KEY_LEFT;
    case KEY_C: return KEY_RIGHT;
    default:    return key;
    }
}
```

ホーム画面の挙動:

| Input | Trigger timing | 挙動 |
| --- | --- | --- |
| `KEY_LEFT`（または内蔵キーボードの `Z`） | pressed/repeat | `switch.wav` を再生し、`switch_right()` を呼び、右方向に次の項目へ回転 |
| `KEY_RIGHT`（または内蔵キーボードの `C`） | pressed/repeat | `switch.wav` を再生し、`switch_left()` を呼び、左方向に次の項目へ回転 |
| `KEY_ENTER` / `KEY_KPENTER` | released | `enter.wav` を再生し、現在のアプリを起動 |
| `KEY_UP` / `KEY_DOWN` or `F` / `X` | pressed/repeat | ホーム画面では現在アクション未定義 |

注意: `handle_home_key()` は left/right キーを press 時に処理するため、長押しすると repeat イベントで連続切り替えが発生します。ENTER とテンキーの ENTER はキーを押し続けたまま起動が繰り返されないよう release 時に起動します。ログタグには古いデバッグ出力との互換性のため、まだ `main_key_switch` が含まれています。

## 7. 組み込みページのキー割り当て概要

各ページはそれぞれの `root_screen_` に `LV_EVENT_KEYBOARD` をバインドします。一般的な慣例は次のとおりです。

| Page | File | Main keys |
| --- | --- | --- |
| `UISTPage` | `ui_app_st.hpp` | ESC/arrow/Enter/Backspace は PTY 制御シーケンスへ変換。HOME 関連状態は終了/外部ロックに使用 |
| `UIGamePage` | `ui_app_game.hpp` | 矢印キーで移動、ENTER で開始/再開始、ESC で戻る |
| `UISetupPage` | `ui_app_setup.hpp` | UP/DOWN または F/X で選択、ENTER/RIGHT または C で入る/確定、ESC/LEFT または Z で戻る。一部ページは R/D 対応 |
| `UIGamePage` | `ui_app_game.hpp` | 共通ページキー処理を使用。ESC で戻る |
| `UIIpPanelPage` | `ui_app_ip_panel.hpp` | 内蔵の F/X/Z/C は `semantic_key` 経由で LV_KEY_* になります。UP/DOWN で選択、ESC で戻る |
| `UISSHPage` | `ui_app_ssh.hpp` | UP/DOWN で Host/Port/User 切替、文字入力、BACKSPACE で削除、ENTER で接続、ESC で戻る |
| `UITankBattlePage` | `ui_app_tank_battle.hpp` | 内蔵の F/X/Z/C は `semantic_key` 経由で移動。SPACE で発射、ESC で戻る |

`LV_EVENT_KEYBOARD` を直接処理して Enter で確定するページは `KEY_ENTER` と `KEY_KPENTER` の両方を受け付ける必要があります。ネイティブの `LV_EVENT_KEY` パスには両方とも `LV_KEY_ENTER` として届きます。

## 8. F/X/Z/C 方向キーの慣例

CardputerZero キーボードでは、`F/X/Z/C` が矢印キーの代替としてよく使われます。コードベースには 3 つのパターンがあります。

1. ホーム画面 `ui_launch_page_input.cpp`: 内蔵キーボードの F/X/Z/C は `semantic_key` 経由で矢印になります。`fzxc_to_arrow()` は `semantic_key` が空のときのフォールバックです。
2. 入力層が内蔵キーボードの F/X/Z/C を `semantic_key`（`KEY_UP/DOWN/LEFT/RIGHT`）と LVGL キー値に正規化します。ページは `semantic_key` またはネイティブの `LV_EVENT_KEY` を読み、`UIIpPanelPage` はもう自分で変換しません。外付けキーボードは F/X/Z/C のままです。

3. ゲームは `game_input_action()` で `semantic_key` を読みます。内蔵 F/X/Z/C は移動、外付けキーボードは文字のままです。

新しいページでは `KEY_F` のようなシンボル名を優先し、生の数値は避けてください。過去のヒントとの互換性のために数値を残す場合は、対応するキー名をコメントで明記してください。

## 9. テキスト入力

SSH、WiFi パスワード、ターミナルなど、一部ページでは文字入力が必要です。

### 9.1 SSH ページの入力

`UISSHPage` は `LV_EVENT_KEYBOARD` を処理して `struct key_item` を読み、`launcher_ui::text_input::key_text(key, item)` で印字可能文字を接続モデルへ追加します。`KEY_BACKSPACE`、`KEY_TAB`、`KEY_ENTER`/`KEY_KPENTER`、`KEY_ESC` はそれぞれ削除、保存、接続、戻るに使います。

```cpp
if (lv_event_get_code(event) != static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD)) return;
const struct key_item *item = launcher_ui::events::keyboard_item(event);
if (launcher_ui::events::is_key_released(event)) return;
const uint32_t key = launcher_ui::events::keyboard_key(event);
model_.append(launcher_ui::text_input::key_text(key, item));
```

`key_text()` は Ctrl/Alt の組み合わせ、0x20 未満のバイト、および DEL（0x7f）に対して空文字を返します。`utf8` を直接読む他のテキストページは制御文字を拒否しますが Alt をチェックしないため、Alt+文字はそのまま入力される場合があります。文字の大文字小文字、Shift、マルチバイト入力は `key_item` の `utf8` / `codepoint` フィールドが提供します。完全なテキスト入力が必要な場合はこれらのフィールドを読んでください。

### 9.2 ターミナル入力

`UISTPage` は `struct key_item` を直接読み、物理キーと UTF-8 テキストを PTY バイトストリームへ変換します。

- `KEY_ENTER` / `KEY_KPENTER` -> `\r`
- `KEY_BACKSPACE` -> `0x7f`
- `KEY_ESC` -> `0x1b`
- 矢印キー -> application cursor mode に応じて `\033[A/B/C/D` または `\033OA/OB/OC/OD`
- 通常文字 -> `key_item::utf8`

ターミナルページは子プロセス終了、画面更新、カーソル点滅、ESC/Home の戻りセマンティクスも扱うため、通常のページより複雑です。

## 10. 外部アプリ実行中の入力処理

外部アプリは `Launch::launch_Exec()` から起動されます。

```cpp
LVGL_RUN_FLAGE = 0;
lv_indev_set_group(indev, NULL);
lv_timer_enable(false);
launcher_ui_lock::instance().yield_for_external_app();

int result = -1;
cp0_signal_process_api(
    {"ExecBlocking", exec, keep_root ? "1" : "0"},
    [&](int code, std::string) { result = code; });

lv_timer_enable(true);
launch_page_->show_home_screen();
if (launcher_ui_lock::instance().reclaim_after_external_app()) {
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(disp);
}
LVGL_RUN_FLAGE = 1;
```

意味:

- 外部プロセス実行中、APPLaunch は LVGL タイマーを停止し、通常のキュー経由キーボードイベントを受け取らなくなります。
- APPLaunch は `ExecBlocking` の前に自分のページ UI ロックを解放し、復帰したホーム画面を再描画する前に取り戻します。
- ESC 状態は `cp0_esc_state_write()` で更新され、外部プロセス復帰ロジックは `cp0_esc_state_read()` で読み取ります。
- 外部プロセス終了後、ホーム画面、入力グループ、LVGL タイマーが復元されます。

## 11. 入力グループの切り替え

ホーム画面とページはそれぞれ独自の LVGL group を持っています。

- ホーム画面: `UILaunchPage::home_input_group()`。
- 組み込みページ: `AppPageRoot::input_group()`。
- ネストしたターミナル: `UISTPage::input_group()`。

ページを切り替えるときは、同時に入力グループも切り替える必要があります。

```cpp
lv_disp_load_scr(p->screen());
lv_indev_set_group(lv_indev_get_next(NULL), p->input_group());
```

ホーム画面へ戻る場合:

```cpp
launch_page_->show_home_screen();
```

`show_home_screen()` はホーム画面を読み込み、`UILaunchPage::bind_home_input_group()` を呼びます。

画面は切り替わったのに group が古いページを指していると、次のような問題が起こります。

- 表示中のページがキーに反応しない。
- 非表示のページがキーに反応する。
- ネストしたページから出た後の ESC 挙動が異常になる。

## 12. 入力問題のデバッグ

デバイスキーボード層には既にログがあります。

```text
[KBD] enqueue code=... state=... sym=... utf8=... cp=... mods=... run=... home_flag=...
[INDEV] dequeue code=... state=... sym=... utf8=... cp=... active_screen=...
[LAUNCHER] main_key_switch raw=...->code=... state=... sym=...
```

推奨する調査順序:

1. `keyboard_read_thread()` が起動したか、デバイスパスが正しいかを確認します。
2. `[KBD] enqueue` が出るか確認します。出なければ libinput/device/xkb 層の問題です。
3. `[INDEV] dequeue` が出るか確認します。出なければキューが LVGL indev に消費されていない可能性があります。
4. `active_screen` が現在のページ画面か確認します。
5. ページが `root_screen_` に `LV_EVENT_KEYBOARD` をバインドしているか確認します。
6. ページが press、release、repeat のどれを処理しているか、トリガータイミングが不整合でないか確認します。
7. `LVGL_RUN_FLAGE` が 0 か確認します。外部アプリ実行中は通常イベントが破棄されます。

## 13. 新規ページのキー処理に関する推奨事項

新しいページでは次のルールに従ってください。

- リスト/メニューページ: `launcher_ui::events::is_key_released(e)` で `KEY_UP/DOWN/LEFT/RIGHT/ENTER/ESC` を処理します。`LV_EVENT_KEYBOARD` で確定する場合は `KEY_KPENTER` も受け付けてください。
- ゲームページ: 連続動作は `launcher_ui::events::is_key_pressed(e)` で処理し、必要なら repeat も受け付けます。
- テキスト入力ページ: `key_item::utf8` を優先し、`launcher_ui::text_input::key_text()` を再利用します。
- 戻るキー: ESC は現在のページまたは現在のポップアップを閉じる必要があります。多階層ビューではまず前の階層に戻り、その後ホームへ戻ります。
- 方向代替キー: 入力層が内蔵 F/X/Z/C を正規化します。`semantic_key` またはネイティブの `LV_EVENT_KEY` を読んでください。外付けキーボードは F/X/Z/C のままです。
- `struct key_item *` ポインタを保存しないでください。非同期処理が必要なら `key_code`、`utf8` などのフィールドをコピーします。
- 長押し可能なキーでは、確認や起動が繰り返されないよう `KBD_KEY_PRESSED`、`KBD_KEY_REPEATED`、`KBD_KEY_RELEASED` を明示的に区別してください。
