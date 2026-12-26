# cp0_lvgl インターフェースリファレンス

言語: [中文](cp0_lvgl.md) | [English](cp0_lvgl.en.md) | 日本語（このページ）

この文書は `ext_components/cp0_lvgl` の公開インターフェース契約です。新しいページや拡張モジュールは最初にここを参照できます。バグ修正、動作変更、プラットフォーム差異の確認では、必ず `src/` の実装と対応する `*_contract.*` を確認してください。デバイス版と SDL 版は信号名と引数形式を共有しますが、利用できる低レベル機能は異なる場合があります。

## クイックスタート

主なヘッダー:

- `include/hal_lvgl_bsp.h`: C++ 信号宣言と `cp0_file_path`。
- `include/signal_register_plan.h`: 全 `cp0_signal_*` のシグネチャ。
- `include/cp0_lvgl_app.h`: ファイル、ネットワーク、プロセス、バッテリー、バックライト、時刻、sudo の C ABI。
- `include/cp0_cpos_defaults.h`: `cpos.conf` のパスとボードのコンパイル既定値。設定 getter の C ABI は `src/cp0_cpos_config.h` にあります。
- `include/cp0_cpos_kv.h`: ランタイム KV データベースの C ABI（追加/参照/更新/削除）。実装は `src/cp0_cpos_kv.cpp` で、anyany に依存します。
- `include/cp0_lvgl_app_runner.hpp`: LVGL runner。
- `include/ui_app_page.hpp`: ページ基底クラスと起動ヘルパー。

信号はグローバルな eventpp `CallbackList` です。リクエスト型は通常 `std::list<std::string>` を受け取り、0 番目がコマンド、最後が `std::function<void(int, std::string)>` コールバックです。コールバックの `(code, data)` で `code == 0` は成功、負値はエラーです。`data` は空、テキスト、行レコード、または構造体のバイナリです。コールバックが呼び出し元と同じスレッドで実行されるとは限らず、例外を外へ出してはいけません。

サービスを使う前に `cp0_lvgl_init()` を呼びます。`cp0_lvgl_run()` は自動で呼び出します。サービスの有効化は `CONFIG_CP0_LVGL_INIT_*`、初期化順序は `cp0_init_plan` で決まります。無効なサービスには実装がありません。

```cpp
cp0_signal_wifi_api({"Status"}, [](int code, std::string payload) {
    if (code != 0) return;
    // payload: connected:ssid:ip:signal:ethernet
});
```

対応する場合は `cp0_lvgl_app.h` の C ラッパーを優先してください。引数検証と wire データのデコードを行います。

## LVGL とページ API

```cpp
struct Cp0LvglRunOptions {
    std::function<void()> after_lvgl_init;
    std::function<void()> after_resource_init;
    std::function<bool()> setup;
    std::function<bool()> should_quit;
    std::function<void()> teardown;
    std::function<bool()> update_gate;
    std::function<void()> before_sleep;
    bool wake_on_keyboard_input = false;
    std::function<std::uint32_t()> pause_retry_ms;
};
int cp0_lvgl_run(Cp0LvglRunOptions options = {});
void cp0_lvgl_wake();
```

runner は 1 プロセスにつき成功する実行を 1 回だけ許可します。順序は `lv_init`、`after_lvgl_init`、`cp0_lvgl_init`、`after_resource_init`、`setup`、LVGL timer loop、`teardown`、サービス解放です。`setup` が false、例外、または display 作成失敗の場合は 1 を返します。`should_quit` が true になると終了し、`cp0_lvgl_wake()` は次の timer を待つ loop を起こします。

フレームフック: `cp0_lvgl` 自体は画面所有権も UI ロックも実装しません。`update_gate` は中立的な汎用のフレームゲートで、LVGL スレッド上で各ループの先頭に呼ばれます。false を返すと runner は `LVGL_RUN_FLAGE = 0` にして保留中の入力を破棄し、次の wake まで眠ります。デバイスでは `wake_on_keyboard_input` が有効ならキーボードまたは `cp0_lvgl_wake()` まで待ちます。`pause_retry_ms` が正の値（例えば待機スレッドの作成失敗やロックファイルのオープン失敗で 1000 ms）を返す場合は、その時間だけ待ってから再試行します。`wake_on_keyboard_input` が false のときデバイスは `pause_retry_ms` を使わず常に 200 ms 後に再試行し、SDL バックエンドは常に 100 ms 後に再試行します。ゲートが再び開くと runner は `LVGL_RUN_FLAGE = 1` にして画面全体の再描画を保留します。runner は入力の配信後、`lv_timer_handler()` を呼ぶ前にゲートをもう一度確認します。入力コールバックがブロックしてゲート状態を変える可能性があるためです。`before_sleep` は runner が次のイベントを待ってブロックする直前（各更新後とアイドル／一時停止の待機前）に LVGL スレッドで呼ばれ、ゲート所有者が描画リソースを解放するために使います。これらのフックが不要な使用側は空のままでよく、ページ UI ロックの実装に使うのは APPLaunch のみです（APPLaunch の C2 ブロッキング flock 待機スレッドも含み、そのスレッドは APPLaunch の `main.cpp` で注入したコールバックから `cp0_lvgl_wake()` を呼びます。`cp0_lvgl_wake()` は semaphore を post するだけです）。`cp0_lvgl` 上に構築された他のプログラムが画面をロックするために使ってはいけません。フックから投げられた例外は捕捉してログに記録します（`update_gate` の例外は true として扱います）。

runner の再描画 (C4): 初回フレームだけが runner の同期的な `lv_refr_now()` で、しかも runner が idle でない場合に限ります。pause からの復帰、idle 待機、`LV_NO_TIMER_READY` は `pending_full_repaint` を立てるだけにし、次のアクティブな反復で `request_full_repaint()`（`lv_obj_invalidate(lv_screen_active())` と `lv_timer_ready(lv_display_get_refr_timer())`）を呼んで、LVGL タイマー有効のまま `lv_timer_handler()` 内で画面全体を再描画します。idle 中やタイマー無効中に runner ループから同期的に描画してはいけません。この契約は `projects/APPLaunch/tests/test_runner_refresh_contract.py` で固定されています。

`AppPageRoot` は LVGL screen と input group を所有します。`AppPage` は `ui_APP_Container` と top bar を追加し、`AppPageWithBottomBarLayout` は `ui_BOTTOM_Container` を追加します。既存ページには `cp0_lvgl_start_app_page(AppPageRoot&)`、構築とロードには `cp0_lvgl_start_app<PageT>(args...)` を使います。ページの生成と破棄は LVGL スレッドで行い、root screen を手動で削除しないでください。標準 top bar の高さは 20 px です。

## 公開 C ABI

宣言は `include/cp0_lvgl_app.h` と `include/hal_lvgl_bsp.h` にあり、`cpos.conf` の getter は `src/cp0_cpos_config.h`、ランタイム KV データベースの API は `include/cp0_cpos_kv.h` に別途宣言されています。特記がない限り 0 は成功、負値は失敗です。

### ファイルとパス

```c
void cp0_lvgl_init(void);
const char *cp0_file_path_c(const char *file);
int cp0_external_keyboard_config_enabled(void);
int cp0_dir_list(const char *path, cp0_dirent_t *entries, int max_entries, int *out_count);
cp0_watcher_t cp0_dir_watch_start(const char *path);
int cp0_dir_watch_poll(cp0_watcher_t watcher);
void cp0_dir_watch_stop(cp0_watcher_t watcher);
int cp0_file_read_first_line(const char *path, char *out, int out_size);
```

`cp0_file_path_c` は `applications`、`appstore_exec`、`calculator_exec`、`adb_helper`、`launcher_settings`、`oobe_marker`、`home_dir`、`keyboard_device`、`keyboard_map`、`share/images/`、`share/audio/`、フォントなどの論理名を解決します。返される C 文字列はスレッドローカルキャッシュに属するため、長く保持する場合はコピーしてください。`keyboard_device` は呼び出しごとに再解決され、返却ポインタは同じスレッドの次の検索で上書きされます。保持する必要がある場合は `std::string` へコピーしてください。watcher handle はモジュール所有の非ゼロ値で、対応する start/poll/stop の組だけで使用します。

`cp0_external_keyboard_config_enabled` は設定キー `external_keyboard` を読み、値が完全に `"1"` の場合だけ `1` を返します。キーがない場合、値が不正な場合、読み取りに失敗した場合は `0`（無効）を返します。設定サービスが初期化されている場合はその設定値を返します。初期化されていない場合、デバイスビルドはデスクトップユーザーの `~/.config/cardputerzero/config.json` にフォールバックし、そのキャッシュ値を約 1 秒ごとに更新します。SDL ビルドは既定の無効値を返します。SDL キーボード backend はこのスイッチを使わないため、ホストキーボードの入力には影響しません。

### `cpos.conf` ハードウェア設定

デバイス側のボードハードウェア設定は `/usr/share/APPLaunch/etc/cpos.conf` で上書きできます。このファイルは任意で、既定ではインストールされません。形式はフラットなドット区切り `key=value`（`#`/`;` の行コメント、空白のトリム、重複キーは後勝ち、未知/不正な行は無視、最大 64 KiB、通常ファイルのみ）。優先順位は `環境変数 > cpos.conf の明示キー > コンパイル既定値` で、`cpos.conf` に同じキーが明示されていても環境変数が常に最優先です。環境変数で上書きできるのは `input.*` と `framebuffer.device` のみで（`APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE`、`LV_LINUX_KEYBOARD_MAP` > `APPLAUNCH_LINUX_KEYBOARD_MAP`、`LV_LINUX_FBDEV_DEVICE` > `APPLAUNCH_LINUX_FBDEV_DEVICE`）、`backlight.*` と `power.*` に環境変数による上書きはありません。`input.keyboard_device` と `framebuffer.device` は複数候補に対応します。環境変数の値は分割・探索せずそのまま使用し最優先で適用され、未設定の場合は `cpos.conf` の明示値がカンマ区切りで最初に存在する候補を探索し、どちらもなければコンパイル既定候補を探索します。コンパイル既定の候補リスト（キーボード/framebuffer/バックライト）は `include/cp0_cpos_defaults.h` で改行（`\n`）区切り、`cpos.conf` 内の候補値はカンマ区切りのままです。既定のキーボード候補は旧ボード I2C と CardputerQ SPI をカバーするため、1 つの設定を複数機種で共有できます。

設定は初回のハードウェアパラメータアクセス時に一度だけ遅延ロードされ、プロセス内の読み取り専用スナップショットとして保持されます。実行中の再読み込みはありません。ファイルがない場合やキーが欠けている場合は `include/cp0_cpos_defaults.h` のコンパイル既定値が使われ、プログラムがこのファイルを書き戻すことはありません。

C ABI は `src/cp0_cpos_config.h` にのみ宣言されています（C ソース用）：

```c
typedef struct cp0_cpos_power_gpio {
    const char *chip;
    const char *line;
    int active_low;
    const char *led;
} cp0_cpos_power_gpio_t;

const char *cp0_cpos_keyboard_device(void);
const char *cp0_cpos_keyboard_map(void);
size_t cp0_cpos_keyboard_device_candidate_count(void);
const char *cp0_cpos_keyboard_device_candidate_at(size_t index);
const char *cp0_cpos_framebuffer_device(void);   /* 順序付き候補から解決したパス */
size_t cp0_cpos_backlight_device_count(void);
const char *cp0_cpos_backlight_device_at(size_t index);
int cp0_cpos_extport_gpio(const char *name, cp0_cpos_power_gpio_t *out);
```

- `input.keyboard_device` / `input.keyboard_map`: キーボード evdev ノード（カンマ区切り候補可）と keymap パス。候補は `cpos.conf` の `input.keyboard_device`（カンマ区切り）またはコンパイル既定 `CP0_CPOS_DEFAULT_KEYBOARD_DEVICES`（改行区切り）から取得し、旧ボード I2C `/dev/input/by-path/platform-3f804000.i2c-event` を優先して CardputerQ SPI `/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event` にフォールバックします。ランタイム キーボード resolver（`cp0_keyboard_device.{c,h}`）は `cp0_cpos_keyboard_device_candidate_count()` / `cp0_cpos_keyboard_device_candidate_at()` でこの候補リストを読み、`APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE` の明示上書きを適用します。ノードが後から出現した場合は 2 秒ごとに再試行し、libinput に拒否された候補は次の候補へフォールバックします。`cp0_cpos_keyboard_device()` は設定層の静的スナップショット getter（最初に存在する候補、どれもなければ最初の候補）で、ランタイムの再試行は行いません。`commount.c` は明示的な環境変数上書きのみをエクスポートし、`cp0_lvgl_keyboard.c`、`cp0_external_app_runner.cpp`、`cp0_file_path("keyboard_device")` はランタイム resolver を通じて都度解決します。keymap の既定は `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map` です。
- `framebuffer.device`: 明示的な framebuffer パス（カンマ区切り候補可、最初に存在するものを採用）。未設定時は従来の自動検出順を維持します：`/dev/fb_lcd`（最初の候補）→ `/proc/fb` の行に `st7789`（`fb_st7789v` など）を含む `/dev/fb<N>` → `/dev/fb0`（残りの既定候補）。いずれも存在しなければ `/dev/fb_lcd` にフォールバックします。既定候補リスト `CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES`、`/proc/fb` パス、パネルトークンのマクロは `include/cp0_cpos_defaults.h` にあり、`/proc/fb` の探索は resolver（`parse_proc_fb_panel_device()` / `find_proc_fb_panel_device()`）が行います。明示設定や環境変数がある場合は探索をスキップします。パネル blank、スクリーンショット、RPC フレーム取得にも使われます。
- `backlight.device` / `backlight.devices`: 単一パスまたはカンマ区切りの候補。`backlight.devices` が優先されます。既定は旧ボードの `/sys/class/backlight/backlight` を先に、CardputerQ の新 SPI `/sys/class/backlight/4a80000.spi:spidev@0:backlight` を後に並べ、最初に存在するディレクトリを採用します（どちらか一方しか存在しない場合の動作は変わりません）。
- `power.ext5v.*` / `power.grove5v.*` / `power.grove5v_iic.*` / `power.qwiic.*`: `chip`（`/dev/gpiochipN` または `m5io-hub-gpio` のようなチップ名/label）、`line`（数値オフセットまたは `13`/`HAT_EN` のような line 名）、`active_low`（`0`/`1`/`true`/`false`）、`led`（LED brightness の sysfs パス。空にすると LED 経路を無効化）。既定は `/proc/cardputerzero_hw_id`（旧ボード）→ `/sys/bus/platform/drivers/m5io-hub-gpio`（CardputerQ、四系統 `ext_5v_out`/`grove_5v_out_uart`/`grove_5v_out_iic`/`qwiic_out`）→ 旧 `gpiochip0` フォールバックの順で自動選択されます。

既定候補は CardputerZero と CardputerQ の両方をカバーし、`input.keyboard_device`・`framebuffer.device`・`backlight.*` は `cpos.conf` 内でカンマ区切り候補に対応するため（コンパイル既定リストは `\n` 区切り）、1 つの `cpos.conf` を複数機種で再利用できます（不足/未知のキーはキー単位でフォールバック）。

キー一覧、形式、例、トラブルシューティングは [cpos-config.md](cpos-config.md)（中国語）を参照してください。

### ランタイム KV データベース

`src/cp0_cpos_kv.cpp` がプロセス全体の KV データベース（`std::unordered_map<std::string, any>`、値は anyany の `any` で保持）を所有し、`include/cp0_cpos_kv.h` が cp0_lvgl 内部および呼び出し元からグローバルに使えるスレッドセーフな C ABI を公開します。マップとロックは cpp 内に閉じており、データベースはプロセス起動時は空で、`cpos.conf` や `config.json` から自動ロードされません。`cp0_lvgl` の Kconfig は `ANYANY_ENABLED` に依存し `ANYANY_SRC_ENABLED` を select し、`REQUIREMENTS` で `anyany` をリンクします。

- キーは空でない文字列（`wifi.ssid` のようなドット区切りを推奨）。`set_*` は upsert で、キーとその型を追加または上書きします。
- C ABI は `bool`、`int64_t`、`double`、`std::string` を公開します。内部マップは他の C++ 型も保持でき、`cp0_cpos_kv_type()` はそれらを `CP0_CPOS_KV_TYPE_OTHER` として返します。
- 追加/更新：`cp0_cpos_kv_set_int(key, value)`、`set_int64`、`set_double`、`set_bool(key, 0|1)`、`set_str(key, value)`。不正な引数（空キー、`set_str` の `value == NULL`）は 0、成功は 1 を返します。
- 参照：`cp0_cpos_kv_has(key)`、`cp0_cpos_kv_type(key)`、`cp0_cpos_kv_count()`。`get_int/int64/double/bool(key, fallback)` はキー不在または型不一致時に fallback を返します（`get_double` は整数も受け付けます）。`get_str(key, fallback, out, out_size)` は成功時 0、失敗時は fallback を書き込んで -1 を返します（バッファ不足時は切り詰めた値を書き込みます）。
- C++ 拡張（`#ifdef __cplusplus`）：`cp0_cpos_kv_set_any(key, any)` で任意のコピー可能な C++ 型を保存でき、`cp0_cpos_kv_get_any(key, any&)` で `any` を取得、`cp0_cpos_kv_get_value<T>(key, out)` で厳密な型一致の値を取り出します。これらのキーの `cp0_cpos_kv_type()` は `CP0_CPOS_KV_TYPE_OTHER` を返し、スカラー getter からは無視されます。`set_any` は空の `any` を拒否します。
- 削除：`cp0_cpos_kv_remove(key)` は 1/0 を返し、`cp0_cpos_kv_clear()` は全削除します。
- 変更通知（イベントバス）：`src/cp0_cpos_kv.cpp` にはプロセス全体の変更バス `cp0_cpos_kv_event_bus_t`（内部は `eventpp::EventDispatcher<std::string, void(const cp0_cpos_kv_event_t &)>`）もあり、イベントキーは KV キーです（空文字列 `""` は全キーを表すワイルドカードのイベントキーで、有効な KV キーにはなりません）。保存値は引き続き `any` で、キーごとの publisher は map の値ではなくバス側に置かれます。
  - 成功した `set_*` は毎回 `CP0_CPOS_KV_EVENT_SET` を発行し（値が変わらない書き込みも含む）、既存キーの `remove` 成功時は `CP0_CPOS_KV_EVENT_REMOVE` を発行します。`clear()` は削除したキーごとに `REMOVE` を 1 回発行します（空のときは発行しません）。イベントが運ぶのは `key`、`type`、変更前後の値型 `previous_type`/`current_type` だけで、値のスナップショットは含みません。リスナーは `get_*()` で現在値を読み取ります。
  - C ABI：`cp0_cpos_kv_subscribe(key, listener, user_data)` は 1 つのキーを購読し、`key == NULL` で全キーを購読します（非 0 の購読 id を返します）。`cp0_cpos_kv_unsubscribe(id)` で解除します（成功 1、未知の id は 0）。
  - C++：`cp0_cpos_kv_event_bus()` がこのスレッドセーフなバス（`cp0_cpos_kv_event_bus_t`。`appendListener`/`removeListener`/`hasAnyListener` のインターフェースを持ち、内部で `eventpp::EventDispatcher` を包みます）を返します。特定キーはそのキー、全キーは `""` で購読します。C の購読と C++ のリスナーは同じバスと同じワイルドカード経路を共有します。
  - リスナーは書き込みスレッド上で同期実行され、ストアロックを解放してから呼ばれるため、コールバック内から任意の KV API（再書き込み、`remove`、`subscribe`/`unsubscribe`）を安全に呼べます。同じイベントはまず完全一致のキーのリスナーに、次にワイルドカードのリスナーに届きます。発行時は内部ロック下で完全一致キーとワイルドカードのリスナーをスナップショットし、ロックを外してから順に呼び出します。発行開始後に追加されたリスナーは次の発行から有効になり、順番が来る前に削除されたリスナーはスキップされ、すでに実行中のコールバックは待ちません。別スレッドが書き込む場合、リスナーが並行して実行されることがあります。`event` とその `key` はコールバック中のみ有効です。リスナーごとに投げられた例外は捕捉して破棄されます（書き込み結果は確定済みで、残りのリスナーは実行を続けます）。コールバックが LVGL スレッド以外の場合は、UI 更新側で LVGL スレッドへ戻してください。
- すべての関数は内部でロックし、並行呼び出しに対応します。`get_*` はコピーまたは呼び出し元バッファへの書き込みのみで、内部ポインタを公開しません。

### キーボード入力

`include/keyboard_input.h` は一時停止・復帰・ページ引き継ぎで共有するキュー API を提供します：

```c
void cp0_keyboard_set_external_handover(bool active);
void cp0_keyboard_resume_from_handover(void);
bool cp0_keyboard_take_discarded_shift(void);
void cp0_keyboard_discard_pending_events(void);
```

- `cp0_keyboard_set_external_handover(true)` は外部プログラムへページを引き渡すときに呼びます。ESC ウォッチドッグ状態をリセットし、引き継ぎ中および引き継ぎ前から押され続けている ESC のリピート・解放による更新を抑止します。`false` に戻しても runner がまだ `LVGL_RUN_FLAGE=1` を復元していない復帰直後の窓ではキーを抑止し続け、復帰後に新しく押した ESC は通常どおり更新されます。外部アプリを明示的に起動する経路では `false` のままにし、自動入力の ESC 状態更新を維持します。
- `cp0_keyboard_resume_from_handover()` は runner が `LVGL_RUN_FLAGE=1` を復元した後に呼び、引き継ぎ後の抑止窓を終了します。これにより復帰後に新しいキーなしで明示的な外部アプリを起動しても、自動入力の ESC 状態が更新されます。呼ばない場合も、`LVGL_RUN_FLAGE=1` の状態で次にキーが push された時点で窓は終了します。
- `cp0_keyboard_take_discarded_shift()` は一時停止・キュー消去で Shift の押下/解放を破棄した記録を読み取ってクリアします。`true` を返した場合、呼び出し側は固定 Shift 状態を消してください。
- `cp0_keyboard_discard_pending_events()` はウィンドウ層に残ったキーボード/テキスト/マウスイベントを破棄し、ウィンドウ終了・終了イベントは残します。デバイスおよび SDL バックエンドでは LVGL キーパッドおよびポインター入力デバイスの押下/アクティブオブジェクト状態をリセットし、押されていたオブジェクトへ `LV_EVENT_INDEV_RESET` を送ります。SDL バックエンドではさらに SDL マウスドライバーの押下状態もリセットし、解放が失われた後にポインターが押されたまま残ったり長押しを発生させたりしないようにします。

### ネットワークと Wi-Fi

`cp0_network_list`、`cp0_wifi_status_read`、`cp0_wifi_scan`、`cp0_wifi_connect`、`cp0_wifi_connect_hidden`、`cp0_wifi_profile_forget`、`cp0_wifi_profile_exists`、`cp0_wifi_disconnect_active`、`cp0_wifi_radio_enabled`、`cp0_wifi_radio_set_enabled` を提供します。scan は AP 数、または `CP0_WIFI_ERROR_INVALID=-1`、`RADIO_OFF=-2`、`AUTH=-3`、`NOT_FOUND=-4`、`IP_CONFIG=-5`、`SERVICE=-6`、`TIMEOUT=-7` を返します。`signal` は通常 RSSI dBm ですが、旧 backend は 0..100 の場合があります。

### プロセス、システム、sudo

`cp0_process_exec_blocking`、`cp0_process_spawn`、`cp0_process_stop`、`cp0_process_check_lock`、`cp0_process_kill`、shutdown/reboot、argv 実行・捕捉 API を提供します。`keep_root` と `background` は 0/1、`grace_ms` の上限は 300000 です。`cp0_process_run_sudo` は deprecated なので使用せず、非同期 sudo を使います。外部実行前に `cp0_desktop_exec_is_safe` を確認してください。

`cp0_process_check_lock(path, holder_pid)`（および process signal `CheckLock path`）は、ロックファイルが POSIX レコードロックまたは BSD `flock`（APPLaunch のページ UI ロックプロトコル）で保持されているかを調べます。返却/コールバック code は `0` 未ロック、`>0` ロック済み（保持者 PID が判明すれば `holder_pid`/data に PID、不明なら `holder_pid = 0` かつ code `1`。判明した PID は従来の `F_GETLK` 契約どおり code としても返します）、`-1` エラー（path が null/空、open/fstat/プローブ失敗、非通常ファイル、プローブ非対応）。C ラッパー `cp0_process_check_lock(path, NULL)` は PID を破棄してコードのみ返すことができ、null `holder_pid` で `-1` を返すのは `cp0_lock_probe::probe_lock` / `cp0_process_lifecycle::check_lock` のみです。`cp0_process_lifecycle::check_lock` は `cp0_lock_probe::probe_lock` に委譲し、`O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW`（EACCES/EROFS では `O_RDONLY` にフォールバック、`O_NONBLOCK` 付き。通常ファイルのみ）で開き、`F_GETLK` で POSIX レコードロックを確認した後、`LOCK_EX` を短時間取得・解放して `flock` を検出します。保持者 PID は `F_GETLK` または Linux `/proc/locks` からベストエフォートで取得します（macOS は `flock` を検出できますが `/proc/locks` がないため PID は `0`）。プローブ fd を閉じると呼び出し元自身がそのファイルに持つ POSIX レコードロックが解放される場合があります。`CheckLock` は診断用プローブであり所有権プリミティブではなく、`cp0_lvgl` は UI ロックを実装しません。SDL バックエンドは同じプローブに委譲します。ネイティブ Windows SDL2 SCons プロファイルは probe/lifecycle をコンパイルして SDL HAL から委譲するため `-1` を返し、`0`（未ロック）を返すのは CMake エミュレーターの Win32 HAL stub（`cp0_hal_stubs_win32.c`）と Web HAL stub（`cp0_hal_stubs_web.c`）のみです。

`cp0_sudo_run_argv_async`、`cp0_sudo_run_shell_async`、拡張版 `cp0_sudo_run_argv_async_ex` は output/completion callback と callback thread を受け取ります。`CP0_SUDO_CALLBACK_LVGL` は LVGL スレッド、`CP0_SUDO_CALLBACK_WORKER` は worker スレッドで実行します。出力は順序保証されますが LVGL 配信には上限付き backpressure があるため、callback はすぐ戻してください。完了結果は `SUCCESS`、`AUTH_FAILED`、`EXEC_FAILED`、`CANCELLED`、`TIMED_OUT` です。request id は `cp0_sudo_cancel` でキャンセルできます。未知または期限切れ id は `-ENOENT` です。

### バッテリー、バックライト、時刻

`cp0_battery_read` は最新のバックグラウンド snapshot のみを読み、ハードウェア I/O は行いません。`valid == 1` の場合だけ利用します。`cp0_bq27220_calibrate` の index は 0..3、バックライト書き込みは 0..max に clamp されます。デバイス側では既定で、バックライトの sysfs デバイスを `/sys/class/backlight/backlight`（旧来/汎用）→ `/sys/class/backlight/4a80000.spi:spidev@0:backlight`（CardputerQ の新しい SPI パネル）の順で解決し、存在する最初のディレクトリを使います。候補リストは `cpos.conf` の `backlight.devices`/`backlight.device` で上書きできます（前節参照）。どちらも存在しない場合、`cp0_backlight_read` は -1、`cp0_backlight_max` は 100、`cp0_backlight_write` は -1 を返します。SDL/web/win32 バックエンドは sysfs にアクセスせず、stub 動作を維持します。`cp0_time_set` の形式は `YYYY-MM-DD HH:MM:SS` で、RTC を永続化するには NTP を無効にします。Ethernet/account 情報、時刻文字列、背景更新も提供します。

## `cp0_signal_*` 完全な使い方

以下の `args` はすべて `std::list<std::string>` で、0 番目がコマンドです。特記しない request callback は `void(int code, std::string data)` です。

### Audio

- `cp0_signal_audio_play(std::string path)`: パスを再生する一方向信号。
- `cp0_signal_audio_cap(bool enable)`: 録音の開始/停止。
- `cp0_signal_system_play(std::string name)`: システム音を名前で再生。追加名は `RegisterSystemSounds` で登録します。
- `cp0_signal_audio_setup`: `{"set_callback"}`、`{"set_waveform"}` または `{"set_waveform","0"}`、`{"stop_play"}`。
- `cp0_signal_audio_api`: `PlayFile path`、`Play asset`、`PlayPause`、`PlayContinue`、`PlayEnd`、`Cap`、`CapPause`、`CapContinue`、`CapEnd`、`CapFileSave path`、`SetCallback`、`Preload`、`VolumeRead`、`VolumeWrite 0..100`、`DefaultSink`（sink 名。実 sink がない backend は code -1 と空 data）、`MuteRead`、`MuteToggle`、`SetSystemSoundNames [最大3名]`、`RegisterSystemSounds [1..32名]`、`SystemSoundPlay 0..2`、`SystemSoundSuspend`、`SystemSoundPrepare`、`SystemSoundEnable [0/1 または on/off]`。`Preload` は最初の音量操作より前にミキサークライアントを読み込みます。`Play` は区切り文字のない名前を resource として解決し、`PlayFile` は指定パスを使います。キャッシュされたシステム音エンジンはランチャー表示中は開いたままです。`SystemSoundSuspend` はキューと再生中の音が終わってから（約 10 秒のアイドル後）に再生ストリームを解放するため、直後にキューされたロック画面の通知音は途切れません。`SystemSoundPrepare` はプレイヤーを開き直してウォームアップします。アプリが表示中のままエンジンを解放すると、ストリームの再オープンがウォームアップより長引き、40 ms のキー音のような短い通知音が欠落します。

### PTY

`cp0_signal_pty_api` は `Open executable [columns] [rows] [argv...]`（既定 80x24、数値 handle を返す）、`Read handle [max_read]`（既定 4096、最大 1 MiB、code は byte 数）、`Write handle data`、`Resize handle columns rows`、`CheckChild handle`（code 0 は実行中、1 は終了、data は終了コード）、`Close handle` を提供します。handle は PID ではありません。Linux の子プロセスは `TERM=vt100` を設定し、`run_as_user` により権限を下げる場合があります。

### 設定とファイルシステム

`cp0_signal_config_api` のファイルは `$HOME/.config/cardputerzero/config.json` です。コマンドは `Init`、`Save`、`GetInt key fallback`、`SetInt key value`、`GetStr key fallback`、`SetStr key value`、`SetManyAndSave key value [key value...]`。set はメモリだけを変更するため、永続化には `Save` を呼びます。

`cp0_signal_filesystem_api` は `Path logical_name`、`DirList path`、`DirListDetail path`、`Exists path`、`ReadFile path [max_bytes]`、`EnsureDirForUser path`、`Touch path`、`Remove path`、`WatchStart path`、`WatchPoll handle`、`WatchStop handle` を提供します。`Exists` は `1/0`、空または NUL を含むパスは無効、未知コマンドは code -2 です。

### Wi-Fi: `cp0_signal_wifi_api(args, cb)`

Wi-Fi のコマンドは `Status`、`Scan [0..32]`、`Connect ssid [password]`、`ConnectHidden ssid [password]`、`Disconnect`、`ProfileForget ssid`、`ProfileExists ssid`、`ProfileDisconnectActive`、`RadioEnabled`、`RadioSetEnabled on|off|1|0|true|false`。Status は `connected:ssid:ip:signal:ethernet`、Scan は 1 行ごとに `ssid:signal:security:in_use:saved` です。backslash、colon、LF、CR は escape されます。

### Bluetooth と Agent

`cp0_signal_bt_api` は `BtStatus`、`BtList [max=16]`、`BtConnectedList [max=16]`、`BtScan [max=16]`、`BtReset`、`BtPower 0|1`、`BtAlias name`、`BtDiscoverable 0|1`、`BtDiscoveryStart`、`BtDiscoveryStop`、`BtPair address`、`BtCancelPairing address`、`BtConnect address`、`BtDisconnect address`、`BtRemove address` をサポートします。address は `XX:XX:XX:XX:XX:XX`。session API は `BtSessionInit`、`BtSessionDeinit id`、`BtStatusGet id`、`BtConnectedListInit/Get/Deinit id`、`BtScanOn id`、`BtScanOff id` です。`BtScanOn` は約 3 秒ごとに worker から報告するため、終了前に停止してください。

引数を取らない rfkill コマンドは、デバイス種別などの追加引数を拒否します。`BtRfkillStatus` は読み取り専用で、`/sys/class/rfkill/rfkill*/type` から type が `bluetooth` のコントローラを探し、`soft` と `hard` を読みます。固定の rfkill 番号には依存せず、ローカライズされた `rfkill list` の出力も解析しません。成功時は `(0, "unblocked"|"soft"|"hard"|"mixed")` を返します。1 つのコントローラで soft と hard が両方立つ場合は `hard`、複数コントローラの状態が一致しない場合は `mixed`、対象がない場合は非ゼロの `no-device`、読み取り失敗は非ゼロの `read-failed` です。不明な状態を `unblocked` として扱いません。`BtRfkillUnblock` は状態が `soft` のときだけ固定 argv `/usr/sbin/rfkill unblock bluetooth` を実行します（shell を介さず、3 秒上限、reset/終了でキャンセル可能、同じ世代の重複要求はまとめる）。`hard` は `hard-blocked`、`mixed` は `mixed` を返し自動で一括解除せず、`unblocked` は冪等に成功します。コマンドが 0 で終了した後も sysfs を再確認し、`unblocked` でなければ非ゼロエラーを返します。その他の安定したエラーは `permission-denied`、`command-missing`、`timeout`、`cancelled`（および汎用 `unblock-failed`）で、成功は `(0, "")` です。rfkill 要求は独立した実行器で処理され、BlueZ 接続やアダプタの出現を必要としません。BlueZ の `BtReset` は実行中・待機中の rfkill 要求をキャンセルし、reset 完了まで新しい要求を拒否します。コマンド実行とコールバックは worker スレッドで届くことがあるため、UI は自身のイベントループへ marshal してください。SDL バックエンドは両コマンドを注入可能な結果で処理し、システム副作用を持ちません。

APPLaunch は起動時にデバイスツリー `/sys/firmware/devicetree/base/compatible` の互換リストと板型列挙値を `cp0_cpos_kv` にキャッシュします（`board.compatible`、`board_type`。先頭が `arduino,imola` なら CardputerQ、`raspberrypi,0-compute-module` なら CardputerZero、欠落または未知の値は既定で CardputerZero。`09-packaging-deployment-and-systemd` ガイド参照）。以後のプラットフォーム判断はキャッシュ列挙値だけを読みます。`launcher_platform::inspect_product_platform()` が `board_type` キャッシュから `CardputerZero` と判定した場合に限り、Bluetooth ページを開いたときに非同期の `BtRfkillUnblock` を 1 回要求します。`CardputerQ` では開頁は読み取り専用でブロック状態のヒントのみを表示します。明示的なユーザー操作は Q では安全手順（rfkill を読む、`soft` のみ解除してから Powered を書く、`hard`/`mixed` は拒否）を使い、Zero は従来の直接書き込みを維持します。Q の起動時復元では `BtRfkillUnblock` の pending 中も 15 秒の復元期限を守り、コールバックが失われた場合や期限後に到着した場合は `timeout` として有界に終了し、期限後に Powered を書き込みません。

`cp0_signal_bt_agent` のシグネチャは `(uint64_t id, std::string method, std::string device, std::string value, std::function<void(bool accepted, std::string text)> reply)`。BlueZ worker スレッドから来るので、UI 処理を LVGL スレッドへ marshal してから reply を 1 回だけ呼びます。

### Settings: `cp0_signal_settings_api(args, cb)`、process: `cp0_signal_process_api(args, cb)`、OS 情報: `cp0_signal_osinfo_api(args, cb)` / `cp0_signal_timedate_api(args, cb)`

Settings のコマンドは `BacklightRead`、`BacklightMax`、`BacklightWrite value`、`Log topic message`、`TimeStr`、`GpioSet name 0|1`、`GpioGet name`。GPIO 名は `GROVE5V`/`extport_usb`/`grove_5v_out_uart`、`EXT5V`/`extport_5vout`/`ext_5v_out`、`GROVE5V_IIC`/`grove_5v_out_iic`、`QWIIC_OUT`/`qwiic_out`、`BACKLIGHT` です。

Process のコマンドは `ExecBlocking executable keep_root`、`Spawn executable keep_root`、`Stop pid`、`CheckLock path`、`Kill pid grace_ms`、`RunArgv background argv...`、legacy の `RunSudo`、`CaptureArgv argv...`、`AdbStatus`、`DesktopExecIsSafe executable`、`Shutdown`、`Reboot`、`DelayMs milliseconds`。`CheckLock path` の callback code は `0` 未ロック、`>0` ロック済み（保持者 PID が判明すれば PID、不明なら `1`）、`-1` エラーで、data は保持者 PID の十進テキスト（不明なら `0`）です。POSIX レコードロックと BSD `flock` の両方を検出します。OS 情報と timedate は同じ service で、network/account 情報、`TimeSet`、`LocalTime`、`RandomU32`、`NtpGet`、`NtpSet`、背景更新を処理します。

### Battery、screenshot、camera、soundcard

- `cp0_signal_bq27220_api`: `Read` は encoded `cp0_battery_info_t`、`Calibrate index` は 0..3。
- `cp0_signal_screenshot_api`: `Save directory` は BMP を保存し、完全パスを返します。
- `cp0_signal_battery_pub(std::function<void()>)`: active LVGL screen に一度 battery event を発行します。引数は互換性のためで、subscription 登録ではありません。LVGL スレッドで呼びます。
- `cp0_signal_camera_api`: `Open [width] [height]`、`Start`、`Close`、`Stop`、`Capture`、`Photo`、`Status`、`SetCallback`、`SetFrameCallback`、`ZoomIn`、`ZoomOut`、`Pan dx dy`。既定は 320x150、libcamera がない場合は -10。frame callback は別スレッドの場合があるため LVGL へ marshal します。
- `cp0_signal_soundcard_api`: `ListCards`、`ListControls card_index`、`GetControlDetail card_index control`、`SetControl card_index control value`。値は raw `amixer` テキストです。

### Sudo signal

`cp0_signal_sudo_argv_async` は `(argv, auth_timeout_ms, exec_timeout_ms, complete, started)` を受け取ります。先に `started(ret, request_id)`、その後に `complete(result_code, exit_code)` が 1 回呼ばれます。`cp0_signal_sudo_cancel(request_id, done)` でキャンセルし、`done(0)` は受理を意味します。

`cp0_signal_system_admin_async` は `AdbSet 0|1`、`AdbAuthorize public_key`（680..2048 byte、改行なし）、`AdbRevoke fingerprint`（64 桁の小文字 hex）、`AdbClearAuthorizations`、`NtpSet 0|1`、`TimeSet YYYY-MM-DD HH:MM:SS` のみを受け付けます。不正引数では `started(-EINVAL, 0)` だけが呼ばれ、complete は呼ばれません。画面を離れる時や timeout 時には request id をキャンセルしてください。

`cp0_signal_network()` と `cp0_signal_forkexec()` は plan に残る予約宣言ですが、現在の `cp0_lvgl` には登録実装がありません。呼び出す前に実装の存在を確認してください。

## 変更とデバッグのルール

1. call site を変更する前に本書と `include/signal_register_plan.h` を読みます。
2. インターフェースを変更したら、英語・中国語・日本語の 3 文書、対応 contract、C wrapper、call site、テストを更新します。
3. バグ修正では実装と contract を確認し、callback thread、初期化、teardown、worker、wire escape を検証します。
4. `ext_components/cp0_lvgl/tests/run_tests.sh` を実行します。Linux command、BlueZ、libcamera、framebuffer、sudo に関わる変更は対象デバイスでも検証します。
