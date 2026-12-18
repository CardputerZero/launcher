# 02 - Runtime Framework and Boot Flow

この章では、APPLaunch プロセスのエントリポイントからホーム画面の最初のフレームが表示されるまでの全体経路を説明します。主な参照先は `projects/APPLaunch/main/src/main.cpp`、`projects/APPLaunch/main/ui/ui.cpp`、`projects/APPLaunch/main/ui/launcher_ui_runtime.cpp`、`projects/APPLaunch/main/ui/ui_launch_page.cpp` です。

## 1. Runtime Framework Overview

APPLaunch は単一プロセスの LVGL アプリケーションです。プロセス入口は APPLaunch 固有のループを持たず、`cp0_lvgl` の共有 runner `cp0_lvgl_run()` に setup/teardown callback を渡します。

```text
APPLaunch process
├── main.cpp
│   └── cp0_lvgl_run(options)
│       ├── lv_init() / cp0_lvgl_init()
│       ├── setup callback: launcher_ui::init() / ui_screensaver_init() (lock screen)
│       ├── update_gate / before_sleep hooks: APPLaunch のページ UI ロック (launcher_ui_lock)
│       ├── lv_timer_handler() + semaphore wait
│       └── teardown callback: launcher_ui_lock::instance().shutdown() + launcher_ui::deinit()
└── launcher_ui::init()
    └── LauncherUiRuntime()
        ├── create_display()
        ├── Create Launch / UILaunchPage bound objects
        └── build_launcher_home()
```

主要な特徴:

- LVGL 初期化とプラットフォーム適応初期化は共有 runner で一度だけ実行されます。
- ホーム UI は `LauncherUiRuntime` の制御下で作成され、実際のオブジェクトは `UILaunchPage::create_screen()` で作られます。
- `Launch` / `Launch` は、アプリケーションリスト、起動方式、ステータスバー更新、動的アプリケーションディレクトリの監視を担当します。
- 最初のフレームは共有 runner が `setup()` 後に 1 回だけ同期的に `lv_obj_invalidate()` + `lv_refr_now()` で更新します（C4）。それ以降の画面全体の再描画は `lv_timer_handler()` 内に遅延されます。

## 2. Entry Files and Key Source Paths

| Path | Role |
| --- | --- |
| `projects/APPLaunch/main/src/main.cpp` | runner options と APPLaunch の setup/teardown callback |
| `ext_components/cp0_lvgl/src/cp0_lvgl_app_runner.cpp` | LVGL/プラットフォーム初期化、timer loop、semaphore wait、service shutdown |
| `projects/APPLaunch/main/ui/ui.cpp` | `ui_init()`、グローバルな `LauncherUiRuntime home` を作成する |
| `projects/APPLaunch/main/ui/launcher_ui_runtime.cpp` | LVGL テーマを設定し、ホーム画面を作成し、Launch 連携オブジェクトを作成する |
| `projects/APPLaunch/main/ui/ui_launch_page.cpp` | ホーム画面、起動 GIF、ホーム loading、入力グループ |
| `projects/APPLaunch/main/ui/launch.cpp` | アプリケーションマネージャ。外部/端末/組み込みページを起動し、ステータスバータイマーを所有する |
| `ext_components/cp0_lvgl` | `cp0_lvgl_init()`、ファイルパス、入力、プロセス、システム機能のラッパー |

## 3. `main()` Boot Flow

`main()` のフレームワークコードは次のとおりです。

```cpp
int main(void)
{
    Cp0LvglRunOptions options;
    options.wake_on_keyboard_input = true;
    options.setup = []() {
        launcher_ui::init();
        ui_screensaver_init();
        return true;
    };
    options.teardown = []() {
        launcher_ui_lock::instance().shutdown();
        launcher_ui::deinit();
    };
    launcher_ui_lock::instance().set_callback(
        [](bool locked) { launcher_ui::set_external_ui_lock(locked); });
    launcher_ui_lock::instance().set_wake_callback([] { cp0_lvgl_wake(); });
    options.update_gate = []() { return launcher_ui_lock::instance().begin_frame(); };
    options.before_sleep = []() { launcher_ui_lock::instance().end_frame(); };
    options.pause_retry_ms = []() -> std::uint32_t {
        return launcher_ui_lock::instance().waiter_retry_required() ? 1000u : 0u;
    };
    return cp0_lvgl_run(std::move(options));
}
```

ページ UI ロック（スクリーントークン）は APPLaunch 専用で、`projects/APPLaunch/main/ui/launcher_ui_lock.{hpp,cpp}`（namespace `launcher_ui_lock`）に実装されます。デフォルトパスは `launcher_ui_lock::default_lock_path()` が解決し（ベース名 `kDefaultLockFileName` = `M5CardputerZero-APPLaunch_fcntl.lock`、`kDefaultLockPath` 定数は存在しません）、`$XDG_RUNTIME_DIR/<name>`（絶対かつ書き込み可能なディレクトリ）→ `/run/user/<euid>/<name>`（書き込み可能時）→ 旧 `/tmp/<name>`（両方使えない場合のみ、一度だけ `[UI_LOCK]` 警告）の順です。デバイスのユーザーサービスは `XDG_RUNTIME_DIR=/run/user/1000` で動くため、既定パスは `/run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock` です。`default_lock_path()` は呼び出しごとに環境を読み直し、`launcher_ui_lock::instance()` は初回のみ解決します。ランタイムパスはユーザーごとに分かれるため、別ユーザーで動く書き込み側は `--lock /run/user/<uid>/<name>` を明示します。外部プログラム/スクリプトは生の `exec 9>>...; flock 9` ではなく `ui_lock.py`（チェックアウトでは `scripts/ui_lock.py`、デバイスの APPLaunch `.deb` では `/usr/share/APPLaunch/bin/ui_lock.py` に 0755 でインストール、例: `python3 /usr/share/APPLaunch/bin/ui_lock.py status`；`path`/`status`/`hold`/`run`、`O_CLOEXEC`・通常ファイル検査・取得後 `fstat`/`stat` inode 検証と再オープン再試行）を使ってください。`cp0_lvgl` は UI ロックも `lock_file` パスも実装せず、runner は中性的な `update_gate` / `before_sleep` フックだけを提供します。C2 のブロッキング `flock` 待機スレッドも APPLaunch の `PageUiLock` 内にあり、`main.cpp` がコールバックを `cp0_lvgl_wake()` に接続します。`cp0_lvgl` 上の他プログラム（AppStore、ZClaw、HelloWorld、LaunchWizard）はこれらを設定せず、UI ロックに触れません。

### 3.1 Initialization Phase

1. runner が `lv_init()` と `cp0_lvgl_init()` を実行します。
2. default display が存在することを確認した後、APPLaunch の setup callback を呼びます。
3. setup は `launcher_ui::init()` とロック画面用の `ui_screensaver_init()` を実行します。`LV_EVENT_KEYBOARD` の登録はデバイス/SDL キーボード初期化側で行います。
4. runner が最初の invalidate/refresh（唯一の同期 `lv_refr_now()`）を行い、`lv_timer_handler()` を駆動します。timer がない場合は semaphore、ある場合は期限付き wait を使います。pause 復帰・idle・`LV_NO_TIMER_READY` 後の全画面再描画は `request_full_repaint()` で `lv_timer_handler()` 内に遅延されます。
5. 終了時は teardown 後に sudo/RPC/camera/audio/PTY/input/WiFi/battery/LVGL を順序どおり停止します。

### 3.2 First-Frame Refresh

上のコードは setup/teardown の抜粋です。実装では setup の前に
`after_resource_init` が `cp0_signal_settings_api` でバックライト GPIO
設定を要求し、`launcher_media_controls::restore_startup_backlight()` で通常の輝度を復元し、その結果をログに記録します。

削除されたのは画像が跳ね回るスクリーンセーバーだけで、ロック画面は残っています。`ui_screensaver_*` は既存の呼び出し元との互換性のために維持している名前です。Screen -> DarkTime は自動ロックまでの待機時間を設定し、TAB の 3 秒長押しでもロックできます。Never は自動ロックだけを無効にします。`launcher_ui::deinit()` は `ui_screensaver_deinit()` も呼び出します。

現在の実装では、最初のフレームは共有 runner が `setup()` の完了後に実行します（非 idle のときのみ `lv_obj_invalidate(lv_screen_active())` + `lv_refr_now(nullptr)`）。これは runner が行う唯一の同期再描画です（C4）。pause 復帰・idle 待機・`LV_NO_TIMER_READY` の後は、`pending_full_repaint` を立て、次のアクティブな反復で `request_full_repaint()`（`lv_obj_invalidate(lv_screen_active())` と `lv_timer_ready(lv_display_get_refr_timer())`）を呼び、全画面再描画を LVGL タイマー有効のまま `lv_timer_handler()` 内で実行します。idle 中やタイマー無効中に同期的に描画してはいけません。

### 3.3 Shared Runner Loop

ループは固定 5 ms polling ではなく、`lv_timer_handler()` の次回期限を使います。

```text
Each loop iteration
  -> lv_timer_handler()
  -> no timer: wait on semaphore
  -> timer ready: timed wait until next deadline
```

- `lv_timer_handler()` は LVGL タイマー、アニメーション、入力イベント、再描画を駆動します。
- `cp0_lvgl_wake()` は resume callback から semaphore を post し、新しい timer や作業をすぐに処理します。
- 画面全体の再描画は `request_full_repaint()` により `lv_timer_handler()` 内で行われます（C4）。同期 `lv_refr_now()` は初回フレームのみです。

## 4. From `ui_init()` to Home Object Creation

`ui_init()` は `projects/APPLaunch/main/ui/ui.cpp` にあります。

```cpp
std::unique_ptr<LauncherUiRuntime> home;

void ui_init(void)
{
    home = std::make_unique<LauncherUiRuntime>();
}
```

`LauncherUiRuntime` コンストラクタは次の処理へ進みます。

```cpp
LauncherUiRuntime::LauncherUiRuntime()
{
    create_display();

    launch_ = std::make_shared<Launch>();
    launch_page_ = std::make_shared<UILaunchPage>(launch_);
    launch_->set_launch_page(launch_page_);

    build_launcher_home();
}
```

ここでは順序に注意してください。

1. `create_display()` が最初にフォントマネージャを作成し、LVGL テーマを設定します。
2. `Launch` と `UILaunchPage` を構築し、`Launch::set_launch_page()` によって双方向の協調関係を確立します。
3. `build_launcher_home()` がホーム画面を作成し、`Launch::bind_ui()` を呼んでアプリケーションリストを構築し、入力グループを初期化し、ホーム画面または起動 GIF を表示します。

## 5. Display / Theme Initialization

`LauncherUiRuntime::create_display()` の中核コード:

```cpp
void LauncherUiRuntime::create_display()
{
    fonts_ = std::make_shared<LauncherFonts>();

    dispp_ = lv_disp_get_default();
    theme_ = lv_theme_default_init(
        dispp_,
        lv_palette_main(LV_PALETTE_BLUE),
        lv_palette_main(LV_PALETTE_RED),
        false,
        LV_FONT_DEFAULT);
    lv_disp_set_theme(dispp_, theme_);
}
```

注意点:

- `LauncherFonts` は、ホーム画面とページで共有される FreeType フォントキャッシュです。入口関数は `launcher_fonts()` です。
- `lv_disp_get_default()` は、`cp0_lvgl_init()` がすでに表示デバイスを登録していることに依存します。
- このテーマはベーステーマにすぎません。多くのホームコントロールは、サイズ、色、背景画像、フォントを `ui_launch_page.cpp` 内で手動設定します。

## 6. Home Creation and Display Flow

`LauncherUiRuntime::build_launcher_home()` はホーム画面を表示するための主要なエントリポイントです。

```cpp
void LauncherUiRuntime::build_launcher_home()
{
    LV_EVENT_GET_COMP_CHILD = lv_event_register_id();

    launch_page_->create_screen();
    launch_->bind_ui();
    launch_page_->init_input_group();

#ifndef APPLAUNCH_STARTUP_ANIMATION
    launch_page_->load_home_screen();
#else
#ifdef HAL_PLATFORM_SDL
    launch_page_->load_home_screen();
#else
    const char *gif_path = cp0_file_path_c("logo_output.gif");
    FILE *gif_file = fopen(gif_path, "r");
    if (gif_file) {
        fclose(gif_file);
        launch_page_->start_startup_gif();
    } else {
        launch_page_->load_home_screen();
    }
#endif
#endif
}
```

### 6.1 Home Screen Creation

`UILaunchPage` は `home_base` を継承しているため、ルート画面、上部ステータスバー、コンテンツコンテナ、入力グループは共有ページフレームワークによって準備されます。`UILaunchPage::create_screen()` はホームコンテンツコンテナを埋めるだけで、一度だけ実行されます。

```cpp
void UILaunchPage::create_screen()
{
    if (carousel_elements[kCardCenter])
        return;

    create_app_container(content_container());
}
```

ここでホームカルーセル領域を作成します。5 枚のカード、5 つのタイトル、5 つのページドット、左右の矢印です。左上ロゴ、WiFi インジケータ、時刻ラベル、バッテリーバーは `home_base::creat_Top_UI()` が作成します。

### 6.2 Input Group Binding

ホーム入力グループは `AppPageRoot::input_group()` から得られます。`UILaunchPage::init_input_group()` はこれを互換ブリッジに保存し、アクティブなキーボード入力デバイスへバインドします。

```cpp
void UILaunchPage::init_input_group()
{
    ::home_input_group = input_group();
    bind_home_input_group();
}
```

これにより、キーボードイベントは `screen()` に配送され、LVGL コールバック `on_home_key()` が `handle_home_key()` へディスパッチして左右切り替えと Enter 起動を処理します。

### 6.3 Startup GIF and Home Display

`APPLAUNCH_STARTUP_ANIMATION` が有効で、プラットフォームが SDL ではない場合:

```text
Check cp0_file_path_c("logo_output.gif")
  -> file exists: UILaunchPage::start_startup_gif()
  -> file does not exist: UILaunchPage::load_home_screen()
```

`start_startup_gif()` は独立した GIF 画面を作成し、`this` とともにコールバックをバインドします。

```cpp
startup_gif_ = lv_gif_create(NULL);
lv_gif_set_src(startup_gif_, startup_gif_path_.data());
lv_obj_center(startup_gif_);
lv_obj_add_event_cb(startup_gif_, on_startup_gif_event, LV_EVENT_ALL, this);
lv_disp_load_scr(startup_gif_);
```

GIF 再生が終わると `LV_EVENT_READY` を受け取ります。`on_startup_gif_event()` は所有元の `UILaunchPage` インスタンスに戻り、`handle_startup_gif_event()` が GIF を一時停止してホーム画面を一度だけ読み込みます。

```cpp
if (event_code == LV_EVENT_READY && !startup_gif_done_) {
    startup_gif_done_ = true;
    if (startup_gif_) lv_gif_pause(startup_gif_);
    load_home_screen();
}
```

`load_home_screen()` の責務:

```cpp
show_home_screen();
cp0_signal_audio_api_play_asset("startup.mp3");
```

## 7. Boot Sequence Text

```text
main()
  -> cp0_lvgl_run(options)
      -> lv_init()
      -> cp0_lvgl_init()
      -> setup: register LV_EVENT_KEYBOARD
      -> setup: launcher_ui::init()
      -> new LauncherUiRuntime
          -> create_display()
              -> new LauncherFonts
              -> lv_disp_get_default()
              -> lv_theme_default_init()
          -> new Launch
          -> new UILaunchPage(Launch)
          -> Launch::set_launch_page()
          -> build_launcher_home()
              -> register LV_EVENT_GET_COMP_CHILD
              -> launch_page_->create_screen()
                  -> home_base::creat_Top_UI()
                  -> create_app_container(content_container())
              -> launch_->bind_ui()
                  -> new Launch
                  -> Register fixed/dynamic applications and write them into home slots
                  -> Create status bar and application directory watch timers
              -> launch_page_->init_input_group()
              -> load_home_screen() or start_startup_gif()
      -> lv_obj_invalidate(lv_screen_active())
      -> lv_refr_now(nullptr)
      -> lv_timer_handler() / semaphore wait
      -> teardown: launcher_ui::deinit()
      -> shared service shutdown
```

## 8. External Application Foreground Handoff

`Launch::launch_Exec()` は外部プロセスの実行前に `ui_screensaver_set_foreground(0)` でロック画面を解除・停止し、入力 group を解除し、LVGL timer を停止してから、`launcher_ui_lock::instance().yield_for_external_app()` で APPLaunch のページ UI ロック（スクリーントークン）を手放します。外部アプリはページ UI ロックを使用しません。その後 `cp0_signal_process_api({"ExecBlocking", ...})` を呼び、終了後に timer、ホーム入力 group、ホーム screen を復元し、`reclaim_after_external_app()` でトークンを取り戻してから `lv_refr_now()` で再描画し、`ui_screensaver_set_foreground(1)` で自動ロックの待機時間を再計測します。トークンを取り戻せない場合は同期再描画をスキップし、runner の `update_gate` が次のイテレーションでループを一時停止します。

ページ UI ロックは APPLaunch 専用の実装（`projects/APPLaunch/main/ui/launcher_ui_lock.{hpp,cpp}`、namespace `launcher_ui_lock`、既定パスは `default_lock_path()` が解決：`$XDG_RUNTIME_DIR/<name>` → `/run/user/<euid>/<name>` → 旧 `/tmp/<name>` フォールバック、デバイスでは `/run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock`）で、`cp0_lvgl` は UI ロックを実装しません。トークンを他プログラムが保持している間、`update_gate`（`PageUiLock::begin_frame()`）が false を返し、runner は保留入力を破棄して `LVGL_RUN_FLAGE=0` で次の wake まで眠ります。`begin_frame()` が busy を観測すると `PageUiLock` は別 OFD でブロックする `flock(LOCK_EX)` 待機スレッドを起動し、解放後に unlock/close してから `main.cpp` で注入した `cp0_lvgl_wake()` を呼ぶため、観測済みの busy は C2 で自動復帰します（ポーリングなし）。idle/深睡中の runner は入力 semaphore で待機してゲートを確認しないため、そこで取られた隠れた保持者や、ゲート確認の合間に開始・終了する保持は観測されず、解放だけでは wake しません（その場合はキー入力または `cp0_lvgl_wake()` が必要）。`yield_for_external_app()` の `ExecBlocking` 中は待機スレッドを disarm します。

ページ UI ロック経由の引き継ぎ（C3）は `ui_screensaver_external_handover_begin/end` を使い、ロック画面・深睡・バックライト・ロック/アイドル/黒画面のカウントダウン状態をスナップショットして凍結し、解放時に元の状態へ復元します（ロック/アイドル/黒画面のタイムスタンプは引き継ぎ時間だけずらす。低バッテリーのシャットダウンカウントダウンはずらさず、解放後にタイマーが再開すると期限切れになります（深睡ロック画面では次のキー入力で起きるまでタイマーは動作しません）。引き継ぎ開始時に保留中の TAB 長押しは、一時停止中にキー解放が失われる可能性があるためキャンセルします）。ロック画面からの引き継ぎはロック画面へ、深睡からの引き継ぎは深睡へ戻り、ロック解除やデスクトップ復帰は行いません（引き継ぎ開始時にロック解除の終了アニメーションが進行中だった場合を除き、その場合は解放後に完了します）。引き継ぎ中のキーは破棄され、一時停止/キュー消去時に押下が捨てられたキーの解放も同様に破棄されるため、引き継ぎ中のキーが復帰後にページを操作することはありません。深睡中の引き継ぎで押したキーはパネルを起こさず、解放後も次のキー入力まで深睡のままです。`Launch::launch_Exec()` の明示的な外部アプリ起動だけは従来どおり `ui_screensaver_set_foreground(0/1)` でロック画面をクリアし idle を再計測します。

runner の再描画（C4）: 初回フレームだけが同期 `lv_refr_now()` で、pause 復帰・idle 待機・`LV_NO_TIMER_READY` は `pending_full_repaint` を立て、次のアクティブ反復で `request_full_repaint()`（`lv_obj_invalidate` + `lv_timer_ready(lv_display_get_refr_timer())`）を呼んで `lv_timer_handler()` 内で全画面再描画します。idle 中やタイマー無効中に同期描画しません。プロトコルの詳細はルート `AGENTS.md` の §6.1 を参照してください。

C9 ログ: busy 時 `[UI_LOCK] page UI lock held by another program (<path>, holder pid=<pid|unknown>), UI paused`、解放時 `[UI_LOCK] page UI lock released, UI resumed after <N> ms`、`unavailable` からの回復時 `[UI_LOCK] page UI lock available again (<path>)`。保持者 PID は Linux のみ `/proc/locks` からベストエフォートで取得し、**最初の busy 遷移**時にのみ記録して pause 中は固定されます（idle 間隔なしで切り替わる連鎖保持者/C2 chain はトークン解放までログや `status()` の PID を更新しません）。ポーリングや生存判定には依存しません。`PageUiLock::status()`/`Status` は owns/paused/unavailable/holder_pid/paused_ms を公開します。`ui_lock.py status`（デバイス: `/usr/share/APPLaunch/bin/ui_lock.py status`）は APPLaunch が毎フレーム一瞬トークンを持つため一時的に APPLaunch 自身を保持者として返すことがあります（外部引き継ぎではない）；深睡/idle 中は unlocked です。

C4 P2（スレッド外 LVGL 呼び出しの監査）: 起動サウンドの `SystemSoundPlay` 完了コールバックは system-sound player worker 上で動きますが、APPLaunch コールバックは原子的な状態を `StartupSoundAsyncState` に書くだけで、LVGL スレッドの `startup_sound_timer_cb` が消費します。このコールバック自身は何も確保せず、ページアクセスや LVGL 呼び出しも行いません（音声サービスは従来どおり状態文字列を構築/コピーします；`test_startup_sound_handoff_contract.py`）。SSH `navigate_home` の `lv_async_call` は LVGL スレッド専用と確認済みで、他の APPLaunch worker/audio/sudo/config/process/camera コールバックにスレッド外 LVGL 呼び出しは見つかりませんでした。この経路を変更したときは実機で深睡→復帰を確認してください（深睡中は `/usr/share/APPLaunch/bin/ui_lock.py status` が unlocked、復帰後にバックライト/パネルが復元）。残存: LVGL 9.5 の SW draw/dispatch 内部は未証明、物理キー復帰は未個別検証、他プロジェクト/コンポーネント（`cp0_lvgl` の camera frame callback は worker スレッド）は未監査。

C5 制約: トークンは `lv_timer_handler()` 呼び出し全体（`begin_frame()` で取得し `before_sleep()` で解放）の間保持されるため、LVGL コールバック内のあらゆるブロッキングがトークンを保持し続けます。設計制約としてコールバックを短く保ってください（C1 `ExecBlocking` は先にトークンを譲る）。既知のブロッキング箇所（網羅的ではなく保証でもありません）: `cp0_sudo` の入れ子 `lv_timer_handler()` は `init_sudo_signals()`（runner ループ/トークン前）と `deinit_sudo()`（APPLaunch teardown 後にロック shutdown 済み）のみ、`finish_system_sound_prepare()` はロック画面終了時に音声準備 future を待ってトークン保持中の LVGL スレッドを一時的にブロックし得る（有界な残存）、`settings_page.cpp` の `execute_ethernet_operation` にある同期 Ethernet プロセス待ち（`cp0_signal_process_api` 経由の `CaptureArgv`）は LVGL スレッドで実行されトークン保持中にブロックし得る。決してブロックしないと主張しない。現在の「トークンが描画を覆う」前提は fbdev PARTIAL+mmap かつ同期 `flush_cb` の構成にのみ当てはまり、DRM/ダブルバッファ非同期 flush バックエンドには別の所有権/ロック設計が必要です。マルチ runner は非対応（前景仲裁がなく、フレーム単位のトークン受け渡しでちらつき得る）。プロトコルは 1 runner + 外部保持者（または C3 takeover）です。

## 9. Notes

- 初回フレームの同期 `lv_refr_now()` は runner 内の 1 箇所だけです。それ以外の全画面再描画を runner ループから同期的に呼び出さないでください（C4）。
- トークン保持中の LVGL コールバックにブロッキング処理を追加しないでください（C5）。マルチ runner や DRM 非同期 flush バックエンドは現行トークン設計の対象外です。既定ロックパスは `ui_lock.py path`（チェックアウト: `scripts/ui_lock.py path`、デバイス: `/usr/share/APPLaunch/bin/ui_lock.py path`）で解決し、旧 `/tmp` パスをデバイスの正規パスとして扱わないでください（C6/C7）。`run` は SIGINT/SIGTERM/SIGHUP/SIGQUIT を子プロセスグループへ転送し、最大 5 秒の猶予後に強制終了、子の終了後にのみトークンを解放して子のステータスまたは `128+signal` を返します。`CheckLock` は汎用診断プローブで UI ロック所有権のプリミティブではありません（C8）。
- `cp0_lvgl_init()` は `ui_init()` より前に実行する必要があります。そうしないと `lv_disp_get_default()`、入力デバイス、パス、システムインターフェースが準備できていない可能性があります。
- SDL プラットフォームでは、起動 GIF はデフォルトでスキップされます。`logo_output.gif` を確認して再生するのはデバイス側だけです。
- ホーム入力は `UILaunchPage::bind_home_input_group()` を通して再バインドする必要があります。組み込みページや端末ページからホーム画面へ戻る場合も、このグループを復元する必要があります。
- 外部の独立アプリケーションが実行中は `LVGL_RUN_FLAGE=0` になります。この期間に APPLaunch が UI 更新を続けるとは想定しないでください。
- 外部アプリから復帰できない場合は、`ExecBlocking` callback の完了と `launch_Exec()` の timer/input/foreground 復元を調査してください。
