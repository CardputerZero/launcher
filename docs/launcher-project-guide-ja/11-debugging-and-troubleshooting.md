# 11 - デバッグとトラブルシューティング

この章では、APPLaunch の開発中およびデバイス配備時によくある問題を扱います。基本方針として、UI、アセット、入力ロジックの問題はまず SDL2 ビルドで再現し、その後デバイスログで framebuffer、evdev、権限、systemd の問題を切り分けます。

## 1. よく使うデバッグコマンド

### 1.1 リポジトリとビルド状態を確認

```bash
cd /home/nihao/w2T/github/launcher

git status --short
find docs/launcher工程详细说明 -maxdepth 1 -type f | sort
find projects/APPLaunch/APPLaunch -maxdepth 3 -type f | sort | sed -n '1,160p'
```

### 1.2 SDL2 をローカルでビルドして実行

```bash
cd /home/nihao/w2T/github/launcher/projects/APPLaunch
CONFIG_DEFAULT_FILE=linux_x86_sdl2_config_defaults.mk scons -j8 --implicit-deps-changed
./dist/M5CardputerZero-APPLaunch
```

用途:

- ホームページ、組み込みページ、カルーセルアニメーション、`.desktop` スキャンを素早く確認する。
- LVGL オブジェクト作成とアセットパスを確認する。
- デバイス側 framebuffer、evdev、systemd 権限問題を避ける。

### 1.3 デバイス側 / クロスビルド

```bash
cd /home/nihao/w2T/github/launcher/projects/APPLaunch
CONFIG_DEFAULT_FILE=linux_x86_cross_cp0_config_defaults.mk scons -j8 --implicit-deps-changed
```

デバイス上でネイティブビルドする場合:

```bash
cd /path/to/launcher/projects/APPLaunch
CONFIG_DEFAULT_FILE=config_defaults.mk scons -j4 --implicit-deps-changed
```

### 1.4 APPLaunch 実行時ログを見る

systemd で起動している場合:

```bash
systemctl --user status APPLaunch.service --no-pager
journalctl --user -u APPLaunch.service -b --no-pager
journalctl --user -u APPLaunch.service -f
```

デバイスバイナリを手動実行する場合:

```bash
systemctl --user stop APPLaunch.service
cd /usr/share/APPLaunch
sudo /usr/share/APPLaunch/bin/M5CardputerZero-APPLaunch 2>&1 | tee /tmp/applaunch.log
```

実際のバイナリパスはパッケージングとインストール方法に依存します。ビルド出力 `projects/APPLaunch/dist/M5CardputerZero-APPLaunch` の場合もあります。

### 1.5 実行時アセットを確認

```bash
ls -l /usr/share/APPLaunch
find /usr/share/APPLaunch/share/images -maxdepth 1 -type f | sort | sed -n '1,120p'
find /usr/share/APPLaunch/share/audio -maxdepth 1 -type f | sort
find /usr/share/APPLaunch/share/font -maxdepth 1 -type f | sort
find /usr/share/APPLaunch/applications -maxdepth 1 -type f | sort
```

### 1.6 入力デバイスを確認

```bash
ls -l /dev/input/by-path/
ls -l /dev/input/event*
sudo evtest
```

内蔵キーボード候補（存在する順に探索し、最初に存在するものを採用。I2C 優先・SPI フォールバック。起動時にノードが無い場合は 2 秒ごとに再試行し、libinput に拒否された候補は次の候補へフォールバック）:

1. 旧ボード I2C: `/dev/input/by-path/platform-3f804000.i2c-event`
2. CardputerQ SPI: `/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event`（`/dev/input/cardputer-zero-internal` と同一の event3 を指し、両者は等価）

上書きの優先順位: 環境変数 `APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE`（分割・探索せずそのまま使用、最優先）> `cpos.conf` の `input.keyboard_device`（カンマ区切り候補可、順に探索し拒否された候補はフォールバック）> 既定の候補。コンパイル既定の候補リストは改行（`\n`）区切り、`cpos.conf` 内の候補値はカンマ区切りです。1 つの `cpos.conf` に複数候補を書けば複数機種で共有できます（§1.8 と [cpos-config.md](../cpos-config.md) を参照）。

環境変数で一時的に上書きする場合:

```bash
sudo env APPLAUNCH_LINUX_KEYBOARD_DEVICE=/dev/input/event3 /usr/share/APPLaunch/bin/M5CardputerZero-APPLaunch
```

### 1.7 設定ファイルを確認

```bash
ls -l ~/.config/cardputerzero
cat ~/.config/cardputerzero/config.json
```

よく使う設定キー:

- `app_Game`, `app_Math`, `app_File`, `app_Camera` など: Launcher ページ表示トグル。
- `brightness`: 輝度。
- `volume`: 音量。
- `dark_time`: 自動ロックまでの待機時間。既定値は `30` 秒。`0`/Never は自動ロックだけを無効にし、TAB 長押しは有効です。ロック画面は残り、画像が跳ね回るスクリーンセーバーだけが削除されました。
- `lockscreen_pin`: 任意の 6 桁ロック画面 PIN。既定は無効/空で、salt 付き SHA-256 レコードとして保存されます。不正な設定は無効扱いです。忘れた場合は SSH/SD カードでキーを削除・空にして再起動します。
- `cam_resolution`: カメラ解像度。
- `startup_mode`: 起動モード。
- `extport_usb`, `extport_5vout`: 拡張ポート設定。
- `run_as_user`: 外部プロセスの権限を下げるときに使うユーザー。

上記はユーザー設定です。ボードレベルのハードウェア上書き（キーボード、framebuffer、バックライト、ExtPort 5V）は別の読み取り専用ファイル `/usr/share/APPLaunch/etc/cpos.conf` で行います。§1.8 を参照してください。

### 1.8 cpos.conf ハードウェア設定

`/usr/share/APPLaunch/etc/cpos.conf` は任意のボードレベル ハードウェア上書き設定で、`/var/lib/applaunch/settings` とは別物です。既定ではインストールされません。優先順位は `環境変数 > cpos.conf の明示キー > コンパイル既定値` です（`input.*` と `framebuffer.device` の環境変数は、`cpos.conf` に同じキーが明示されていても常に最優先）。初回のハードウェアパラメータアクセス時に一度だけ遅延ロードされ、読み取り専用（書き戻しなし）で、変更は APPLaunch サービスの再起動後に反映されます。

主な上書き項目:

| 設定キー | 用途 | 既定値 |
| --- | --- | --- |
| `input.keyboard_device` | キーボード evdev ノード（カンマ区切り候補可） | 旧ボード I2C 優先 + CardputerQ SPI 候補（最初に存在するものを採用、どちらもなければ最初の候補） |
| `input.keyboard_map` | TCA8418 keymap ファイル | `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map` |
| `framebuffer.device` | 明示的な framebuffer パス（カンマ区切り候補可） | 既定の自動検出: `/dev/fb_lcd` → `/proc/fb` の `st7789` エントリ → `/dev/fb0`（いずれもなければ `/dev/fb_lcd`） |
| `backlight.devices` / `backlight.device` | バックライト sysfs 候補（カンマ区切り、`devices` 優先） | 旧 `backlight` ノードを先、新 SPI ノードを後（最初に存在するものを採用、片方しかない場合は順序に依存しない） |
| `power.ext5v.*` / `power.grove5v.*` / `power.grove5v_iic.*` / `power.qwiic.*` | ExtPort 5V の `chip`/`line`/`active_low`/`led` | `/proc/cardputerzero_hw_id`（旧ボード）→ `m5io-hub-gpio`（CardputerQ 四系統）→ 旧 `gpiochip0` フォールバックの自動選択 |

環境変数レイヤー: `input.keyboard_device` は `APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE`、`input.keyboard_map` は `LV_LINUX_KEYBOARD_MAP` > `APPLAUNCH_LINUX_KEYBOARD_MAP`、`framebuffer.device` は `LV_LINUX_FBDEV_DEVICE` > `APPLAUNCH_LINUX_FBDEV_DEVICE` に対応します。`backlight.*` と `power.*` に環境変数上書きはありません。**環境変数は常に最優先**で、サービスが設定する `Environment=LV_LINUX_FBDEV_DEVICE=...` なども `cpos.conf` の明示キーを上書きします。環境変数の値は分割・探索せずそのまま使用し、未設定の場合は `input.keyboard_device` と `framebuffer.device` の `cpos.conf` 値がカンマ区切り候補に対応します（最初に存在するものを探索）。どちらも未設定の場合はコンパイル既定候補を探索します（コンパイル既定リストは `\n` 区切り、`cpos.conf` 候補はカンマ区切り）。既定候補は旧ボードと CardputerQ をカバーするため、1 つの `cpos.conf` を複数機種で共有でき、不足/未知のキーはキー単位で既定値にフォールバックします。

ExtPort 5V の既定マッピングは `/proc/cardputerzero_hw_id`（旧ボード）→ `/sys/bus/platform/drivers/m5io-hub-gpio`（CardputerQ: `m5io-hub-gpio`、四系統 `ext_5v_out`/`grove_5v_out_uart`/`grove_5v_out_iic`/`qwiic_out` を line 13/9/14/12 に割り当て、`active_low=0`、各 LED brightness パス付き）→ 旧 `gpiochip0` フォールバックの順で自動選択されます。電源スイッチピンは出力専用（例: `m5io-hub-gpio`）の場合があり、状態読み取りは as-is（`flags=0`、方向を変えない）で行います。`GpioGet` が失敗する、または Settings の ExtPort スイッチが反応しない場合は、`power.*.chip`/`line` の解決と as-is 読み取り実装を確認してください。LED ノードが存在すれば優先使用し、存在しなければ GPIO にフォールバックします。`ext_5v_out` をオフにすると HAT/CAP_EXT 5V と HAT_3V3 のレベル変換ドメインが失われるため、操作前に接続機器を確認してください。

形式、全キー、旧ボード/CardputerQ の例、トラブルシューティングは [cpos-config.md](../cpos-config.md)（中国語）を参照してください。

ファイル確認:

```bash
ls -l /usr/share/APPLaunch/etc/cpos.conf
sudo cat /usr/share/APPLaunch/etc/cpos.conf
```

## 2. ログキーワード早見表

| Keyword | Location | Meaning |
| --- | --- | --- |
| `[BOOT] lv_init() done` | `main.cpp` | LVGL 初期化完了 |
| `[BOOT] cp0_lvgl_init() starting...` | `main.cpp` | プラットフォーム適応層、表示、入力、音声などの初期化開始 |
| `[BOOT] First frame flushed to fb0.` | `main.cpp` | 最初のフレームを表示デバイスへ強制 flush 済み |
| `Entering main loop` | `main.cpp` | メインループ開始 |
| `[LAUNCHER] set panel icon` | `launch.cpp` | ホームアイコン設定成功 |
| `set panel icon missing/unreadable` | `launch.cpp` | アイコンパスが存在しない、または読めない |
| `applications_load: opendir failed` | `launch.cpp` | applications ディレクトリが存在しない、または読めない |
| `missing Name or Exec` | `launch.cpp` | `.desktop` に必須フィールドがない |
| `duplicate Exec` | `launch.cpp` | `.desktop` の Exec が既存アプリと同じ |
| `Launching terminal app` | `launch.cpp` | コマンド実行のため組み込みターミナルページへ入る |
| `Launching external app` | `launch.cpp` | 非ターミナル外部プログラムを開始 |
| `[CP0-APP] ESC DOWN/UP` | `cp0_lvgl_process.cpp` | 外部アプリ実行中に親プロセスが ESC を読んだ |
| `[cp0] Returned to launcher` | `cp0_lvgl_process.cpp` | 外部アプリが終了し、ホームへ戻る準備中 |
| `[HOME_STATUS] connected=` | `launch.cpp` | ホームステータスバーの WiFi/battery 状態を更新 |

## 3. 黒画面のトラブルシューティング

黒画面では、まずプロセスが起動していないのか、LVGL が最初のフレームを flush していないのか、アセット/ページ構築でクラッシュしたのか、外部アプリが framebuffer を占有しているのか、バックライト/輝度が間違っているのかを判断します。

### 3.1 プロセス状態を素早く確認

```bash
pgrep -a M5CardputerZero-APPLaunch
systemctl --user status APPLaunch.service --no-pager
journalctl --user -u APPLaunch.service -b --no-pager | tail -120
```

プロセスがない場合:

- systemd unit の `ExecStart` パスが存在するか確認します。
- バイナリに実行権限があるか確認します。
- バイナリを手動実行して stderr を確認します。

プロセスが繰り返し再起動している場合:

```bash
journalctl --user -u APPLaunch.service -b --no-pager | grep -Ei 'segfault|assert|error|failed|No such|permission'
```

### 3.2 起動ログの停止段階を確認

停止位置により調査方向が変わります。

| Stop point | Possible cause | Troubleshooting direction |
| --- | --- | --- |
| No `[BOOT] lv_init()` | プログラムが実行されていない、または非常に早期にクラッシュ | systemd、バイナリパス、動的ライブラリ、権限 |
| Stops at `cp0_lvgl_init() starting` | 表示/入力/音声/ハードウェア初期化で停止 | framebuffer、evdev、音声デバイス、hardware HAL |
| `ui_init done` appears but screen is black | first-frame flush 失敗、バックライト 0、アセットによりオブジェクト不可視 | framebuffer、バックライト、アセットパス |
| Black after entering main loop | ページ描画問題、外部プログラムがページ UI ロック（スクリーントークン）を保持、または C3 で保存されたロック/深睡状態 | ログの `[UI_LOCK] page UI lock held by another program (<path>, holder pid=<pid|unknown>), UI paused` / `[UI_LOCK] page UI lock released, UI resumed after <N> ms` / `external process owns the screen; launcher state preserved`、デバイスでは `python3 /usr/share/APPLaunch/bin/ui_lock.py path`（チェックアウトでは `python3 scripts/ui_lock.py path`）と `python3 /usr/share/APPLaunch/bin/ui_lock.py status`（またはそのランタイムパスに対する `lsof`/`fuser`）で保持者・外部プロセスを確認。観測済み busy は C2 で自動復帰するが、idle/深睡中に取られた隠れた保持者はキー入力または `cp0_lvgl_wake()` が必要 |

### 3.3 Framebuffer とバックライトを確認

まず framebuffer とバックライトのデバイスノードを確認します。framebuffer の既定自動検出順は `/dev/fb_lcd` → `/proc/fb` の行に `st7789` を含む `/dev/fb<N>` → `/dev/fb0` です（いずれもなければ `/dev/fb_lcd`）。`cpos.conf` の `framebuffer.device` や環境変数が指定されている場合はそちらが優先され、探索は行われません。バックライトには既定で 2 つの候補 sysfs ディレクトリがあり、既定順は旧ノードが先、新 SPI が後で、存在する最初のものを採用します。

1. `/sys/class/backlight/backlight`（旧来/汎用ノード、先）
2. `/sys/class/backlight/4a80000.spi:spidev@0:backlight`（CardputerQ の新しい SPI パネル、後）

```bash
ls -l /dev/fb_lcd /dev/fb0
id
ls -l /sys/class/backlight/
if [ -d /sys/class/backlight/backlight ]; then
    BACKLIGHT=/sys/class/backlight/backlight
else
    BACKLIGHT=/sys/class/backlight/4a80000.spi:spidev@0:backlight
fi
sudo cat "$BACKLIGHT/brightness"
sudo cat "$BACKLIGHT/max_brightness"
```

輝度を上げてみます（同じ順序でバックライトノードを選択します）。

```bash
if [ -d /sys/class/backlight/backlight ]; then
    BACKLIGHT=/sys/class/backlight/backlight
else
    BACKLIGHT=/sys/class/backlight/4a80000.spi:spidev@0:backlight
fi
echo 80 | sudo tee "$BACKLIGHT/brightness"
```

どちらのノードも存在しない場合、デバイス側の `cp0_backlight_read()` は -1、`cp0_backlight_max()` は 100、`cp0_backlight_write()` は -1 を返します。その場合はまずカーネルドライバがバックライト class device を作成しているかを確認してください。

また、APPLaunch サービスは通常、非特権ユーザーで動作します。`sudo` では読み書きできるのに、サービス内からの輝度書き込みだけが失敗する場合（Settings ページが `backlight write failed`、起動ログが `failed to restore working backlight brightness` を記録）、`brightness` ノードの所有者と権限を確認してください。通常は `root:root 0644` なので、イメージ側の udev ルールで launcher ユーザーのグループに権限を付与する必要があります（イメージ既存の `/etc/udev/rules.d/10-leds.rules` と同様に、`SUBSYSTEM=="backlight"` で `chgrp`/`chmod` を実行するルールを追加。実際のグループ名は `id` で確認してください）。

実際のバックライトノードや framebuffer が上記の既定候補と異なる場合は、`/usr/share/APPLaunch/etc/cpos.conf` の `backlight.devices`（カンマ区切り候補、最初に存在するものが有効）または `framebuffer.device` で上書きし、APPLaunch サービスを再起動してください。§1.8 と [cpos-config.md](../cpos-config.md) を参照してください。

Settings ページが以前に非常に低い輝度を保存していた場合は確認します。

```bash
sudo grep '^brightness=' /var/lib/applaunch/settings
```

### 3.4 外部アプリが表示を占有していないか確認

APPLaunch が非ターミナル外部アプリを起動すると、自身の LVGL タイマーを停止し、子プロセス終了を待ちます。外部アプリがハングすると、Launcher が黒画面または無反応のように見える場合があります。

```bash
ps -eo pid,ppid,pgid,stat,cmd | grep -E 'APPLaunch|Calculator|AppStore|my_app' | grep -v grep
```

まず外部アプリのプロセスグループを丁寧に終了するか、内蔵または外付け ESC を約 3 秒押し続けて `cp0_process_exec_blocking()` の SIGTERM を発火させます。

### 3.5 SDL2 で範囲を絞る

SDL2 ビルドが動くがデバイスビルドが黒い場合は、デバイス HAL、framebuffer、バックライト、evdev、権限、systemd を優先して調べます。SDL2 も黒い場合は、UI 構築、アセットパス、LVGL オブジェクトスタイルを優先します。

## 4. アセット欠落のトラブルシューティング

アセット欠落の典型症状は、空白アイコン、背景欠落、フォントフォールバック、音が出ない、ログの `missing/unreadable` です。

### 4.1 ソースと実行時ディレクトリの両方でアセットを確認

```bash
# Source tree
find projects/APPLaunch/APPLaunch/share/images -maxdepth 1 -type f | sort | grep my_icon

# Device side
find /usr/share/APPLaunch/share/images -maxdepth 1 -type f | sort | grep my_icon
```

ソースツリーにはあるがデバイスにない場合:

- 再ビルド、再パッケージ、再インストールします。
- `projects/APPLaunch/main/SConstruct` に `STATIC_FILES += [ADir('../APPLaunch')]` が残っているか確認します。
- パッケージングスクリプトが `APPLaunch/` アセットツリーをパッケージへコピーしているか確認します。

### 4.2 パス表記を確認

組み込みページでの推奨:

```cpp
img_path("my_icon_100.png")
audio_path("key_enter.wav")
```

`.desktop` での推奨:

```ini
Icon=share/images/my_icon_100.png
```

デバイス側ページに `/home/nihao/.../projects/APPLaunch/...` のような開発ホスト絶対パスを書かないでください。インストール後のデバイスアセットルートは `/usr/share/APPLaunch/` です。

### 4.3 画像パスの特殊ケースを理解する

デバイス上では、`cp0_file_path("xxx.png")` は `share/images/xxx.png` を返します。これはカレントディレクトリからの相対パスです。想定外のディレクトリからデバイスバイナリを手動起動すると、画像が見つからないことがあります。作業ディレクトリを `/usr/share/APPLaunch` にして実行するか、正しい systemd `WorkingDirectory` を使ってください。

SDL2 では APPLaunch が `APPLaunch/share` を自動探索しますが、それでもビルド出力は `projects/APPLaunch` から実行することを推奨します。

### 4.4 フォント欠落

フォントファイルを確認:

```bash
find /usr/share/APPLaunch/share/font -maxdepth 1 -type f | sort
```

フォント追加後にクラッシュする、または表示されない場合:

- 拡張子が `.ttf` または `.otf` であることを確認します。
- FreeType ビルド依存関係が利用可能であることを確認します。
- まず `Montserrat-Bold.ttf` や `AlibabaPuHuiTi-3-55-Regular.ttf` など既存フォントでページロジックを検証します。

## 5. 入力が動かない

入力不具合には、ホームページが反応しない、組み込みページが反応しない、外部アプリが反応しない、キーコードマッピングが間違っている、などがあります。

### 5.1 ホームページまたは組み込みページが反応しない

正しい入力グループがバインドされているか確認します。

- ホームページ: `UILaunchPage::bind_home_input_group()`。
- 組み込みページ: ページ作成後、`launch.cpp` が `lv_indev_set_group(lv_indev_get_next(NULL), p->input_group())` を呼びます。
- ホームへ戻る: `Launch::lv_go_back_home()` がホーム入力グループを再バインドします。

組み込みページにイベントを追加する場合、イベントが正しいオブジェクトに付けられており、そのオブジェクトがページ入力グループに属していることを確認してください。既存ページの `event_handler_init()` 実装を参照します。

### 5.2 デバイス evdev にイベントがあるか確認

まず実際のキーボードノードを確認します（既定候補は旧ボード I2C `/dev/input/by-path/platform-3f804000.i2c-event` と CardputerQ SPI `/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event` で、存在性により自動選択されます。CardputerQ の `/dev/input/cardputer-zero-internal` はこれと等価です）:

```bash
ls -l /dev/input/by-path/ /dev/input/event*
ls -l /dev/input/cardputer-zero-internal 2>/dev/null
sudo evtest /dev/input/by-path/platform-3f804000.i2c-event   # 旧ボード既定。CardputerQ では SPI パスまたは cardputer-zero-internal に置き換え
```

どちらの既定候補も存在しない場合（または候補が拒否された場合）は、`/usr/share/APPLaunch/etc/cpos.conf` の `input.keyboard_device` を設定するか（カンマ区切り候補可）、環境変数で一時的に上書きします（環境変数が最優先で、`cpos.conf` の明示キーを上書きします）。内蔵ノードが無くても、Settings → Keyboard → External で `external_keyboard` を有効にすれば（既定は無効）、外付け USB / Bluetooth キーボードは udev のホットプラグで動作します。

```bash
sudo env APPLAUNCH_LINUX_KEYBOARD_DEVICE=/dev/input/event3 /usr/share/APPLaunch/bin/M5CardputerZero-APPLaunch
```

### 5.3 キーコードマッピング問題

関連ファイル:

| File | Purpose |
| --- | --- |
| `ext_components/cp0_lvgl/include/input_keys.h` | 互換入力キー定義 |
| `ext_components/cp0_lvgl/include/keyboard_input.h` | APPLaunch private input header |
| `ext_components/cp0_lvgl/include/keyboard_input.h` | cp0_lvgl input interface |
| `ext_components/cp0_lvgl/src/cp0/cp0_lvgl_keyboard.c` | デバイス側キーボード入力実装 |
| `ext_components/cp0_lvgl/src/sdl/sdl_lvgl_keyboard.c` | SDL2 キーボード入力実装 |

キーマップの既定は `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map` で、`cpos.conf` の `input.keyboard_map` で上書きできます（§1.8 参照）。ファイルがない場合は組み込みテーブルが使われます。

調査方法:

- SDL2 でまず矢印キー、Enter、Esc が期待どおり動くか確認します。
- デバイスでは `evtest` で生のキーコードを読みます。
- `LV_KEY_*` とプロジェクト独自キー値を比較します。
- 外部アプリ実行中は `[CP0-APP] evdev code=... value=...` ログを確認します。

### 5.4 外部アプリの入力が動かない

非ターミナル外部アプリ起動後、APPLaunch は `keyboard_pause()` で Launcher へのキー配信を停止します。キーボードスレッドはポーリングを続け、外付けキーボードが有効なときは抜き差しも処理します。デバイスを EVIOCGRAB はしません。親子両方のプロセスが同じ evdev デバイスを読めます。外部アプリに入力がない場合:

- 外部アプリが同じ `/dev/input/event*` を読んでいるか確認します。
- 実行時ユーザーにその入力デバイスを読む権限があるか確認します。外部アプリは既定で root から通常ユーザーへ下げられる場合があります。
- `run_as_user` 設定を確認するか、`run_as_root` を使う固定組み込み登録を使います。
- まず `Terminal=true` で、コマンドが PTY 内でキーボード入力を受け取れるか確認します。

## 6. 外部アプリから戻れない

外部アプリから戻れない原因は、多くの場合、子プロセスが終了しない、プロセスグループが kill されない、ESC が入力デバイスから読めない、またはアプリが表示を奪ったまま復元しないことです。

### 6.1 通常の復帰経路

`launch.cpp` の `launch_Exec()`:

1. Loading を表示します。
2. `LVGL_RUN_FLAGE = 0` を設定します。
3. `ui_screensaver_set_foreground(0)` でロック画面をクリア・一時停止し、LVGL 入力グループを解除します。
4. `lv_timer_enable(false)` で LVGL タイマーを一時停止し、続けて `launcher_ui_lock::instance().yield_for_external_app()` でページ UI ロックを手放します（外部アプリはこのロックを使用しません。`ExecBlocking` 中は C2 待機スレッドを disarm）。
5. `cp0_signal_process_api({"ExecBlocking", exec, keep_root})` を呼びます。ESC 状態は原子的な `cp0_esc_state_*` API で受け渡します。
6. 子プロセス終了後、タイマーを再有効化し、ホーム入力グループをバインドし、`launch_page_->show_home_screen()` でホーム画面を復元し、Loading を非表示にします。続けて `reclaim_after_external_app()` でページ UI ロックを取り戻し、成功した場合のみ `lv_refr_now()` で再描画します。最後に `ui_screensaver_set_foreground(1)` で自動ロックの待機時間を再計測します。

### 6.2 まず子プロセスがまだ実行中か確認

```bash
ps -eo pid,ppid,pgid,stat,cmd | grep -E 'APPLaunch|my_app|sh -c' | grep -v grep
```

子プロセスがまだ動いている場合:

- アプリ自身に終了させます。
- 内蔵または外付け ESC を約 3 秒押し続けます。
- ログに `[cp0] ESC held ... SIGTERM pgid ...` が含まれるか確認します。

### 6.3 ESC 長押しが効かない

確認:

```bash
journalctl --user -u APPLaunch.service -f | grep -E 'CP0-APP|ESC|Returned'
```

`[CP0-APP] evdev` ログがない場合:

- デフォルトキーボードパスが間違っている可能性があります。
- 親プロセスに入力デバイス権限がない可能性があります。
- 外部アプリまたは別プロセスが入力デバイスを排他的に使用している可能性があります。

ESC DOWN はあるが SIGTERM がない場合:

- 長押し時間が足りません。現在のしきい値は 3 秒です。
- キーコードが `KEY_ESC` ではありません。キーボードマッピングを確認します。

### 6.4 子は終了したがホームページが復元しない

ログに次が含まれるか確認します。

```text
[cp0] Returned to launcher
App ... exited with code ...
```

復帰ログがあるのに画面が異常な場合:

- 外部アプリが framebuffer 状態または terminal mode を変更した可能性があります。
- APPLaunch はホーム切替後に `lv_obj_invalidate()` と `lv_refr_now()` で強制更新を試みています。それでも表示されない場合は framebuffer/backlight を確認します。
- 外部アプリがロックやバックグラウンドプロセスを残し、表示を占有し続けていないか確認します。
- ページ UI ロック経由の引き継ぎ（C3）はロック解除やデスクトップ復帰を行いません（引き継ぎ開始時にロック解除の終了アニメーションが進行中だった場合を除き、その場合は解放後に完了します）。ログに `[UI_LOCK] external process owns the screen; launcher state preserved` と `[UI_LOCK] screen returned to launcher; prior state restored` が出ます。ロック画面/深睡からの引き継ぎでは解放後に元のロック/深睡状態（パネル消灯を含む）へ戻るのが正常です。保留中の TAB 長押しは引き継ぎ開始時にキャンセルされます。明示的な `launch_Exec()` は代わりに `[UI_LOCK] page UI lock yielded for external app` を出します。
- 保持者の解放後に画面が自動復帰しない場合は、runner が busy を観測したか（C2 待機スレッド）を確認します。idle/深睡中はゲートを確認しないため、隠れた保持者では待機スレッドが起動しません。キーを押すか `cp0_lvgl_wake()` を呼んでください。`[UI_LOCK] wake waiter cannot watch the page UI lock file` や `wake helper limit reached` はロックファイルの権限/置換を確認してください。
- C4 P2: 起動サウンドの worker コールバック（APPLaunch コールバック）は `lv_async_call` を呼ばず、原子的な状態を `StartupSoundAsyncState` に書くだけで、LVGL スレッドの `startup_sound_timer_cb` が消費します。このコールバック自身は何も確保せず、ページアクセスや LVGL 呼び出しも行いません（音声サービスは従来どおり状態文字列を構築/コピーします；`tests/test_startup_sound_handoff_contract.py`）。SSH `navigate_home` の `lv_async_call` は LVGL スレッド専用です。深睡復帰が依然として LVGL 描画ディスパッチでハングする場合（LVGL 9.5 SW draw/dispatch 内部は未証明）、`gdb -p <pid> -batch -ex 'thread apply all bt'` で全スレッドスタックを採取し、`APPLaunch.service` を再起動して復旧してください。
- C5 注意: トークンは `lv_timer_handler()` 呼び出し全体の間保持されるため、LVGL コールバック内のあらゆるブロッキングがトークンを保持し続けます。コールバックは短く保ってください。既知のブロッキング箇所（網羅的ではない）: `finish_system_sound_prepare()` はロック終了時に音声準備 future を待ってトークン保持中の LVGL スレッドを一時的にブロックし得ます。`cp0_sudo` の入れ子 `lv_timer_handler()` ループは runner ループ前/teardown 後に限定されます。`settings_page.cpp` の `execute_ethernet_operation` にある同期 Ethernet プロセス待ち（`cp0_signal_process_api` 経由の `CaptureArgv`）は LVGL スレッドで実行されます。トークン設計を「決してブロックしない」と解釈せず、マルチ runner や DRM 非同期 flush バックエンドは現行設計の対象外です。

### 6.5 ロックファイル/保持者の診断（C6/C7/C8/C9）

旧 `/tmp/M5CardputerZero-APPLaunch_fcntl.lock` を固定で使わず、ランタイムパスを解決して探査します:

デバイスにインストールされたラッパーは `/usr/share/APPLaunch/bin/ui_lock.py`（0755、APPLaunch `.deb` のみ；チェックアウトでは `scripts/ui_lock.py`）です:

```bash
export XDG_RUNTIME_DIR=/run/user/1000
python3 /usr/share/APPLaunch/bin/ui_lock.py path
# デバイス既定: /run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock
python3 /usr/share/APPLaunch/bin/ui_lock.py status
# exit 0: unlocked <path>
# exit 1: locked <path> holder pid=<pid|unknown>
# exit 2: 探査エラー（パス使用不可/権限/通常ファイルでない）
lsof "$(python3 /usr/share/APPLaunch/bin/ui_lock.py path)"   # または fuser -v
```

チェックアウトでは `python3 scripts/ui_lock.py ...` に読み替えてください。`run` は親プロセスでトークンを保持し、SIGINT/SIGTERM/SIGHUP/SIGQUIT を子プロセスグループへ転送、最大 5 秒の猶予後に強制終了し、子が終了してからトークンを解放して子の終了ステータスまたは `128+signal` を返します。

APPLaunch は毎フレーム一瞬トークンを持つため、`status` が `locked` かつ保持者 PID が APPLaunch 自身になることがありますが、これは launcher 自身で外部引き継ぎではありません。busy ログ/`status()` の保持者 PID は最初の busy 遷移時に記録され pause 中は固定です（idle 間隔なしの連鎖保持者は解放まで更新しません）。深睡/idle 中は unlocked である想定です（この経路を変更したときは実機で確認してください）。`status` の探査は一瞬ロックを取るため、ランチャーの毎フレーム探査と重なると pause/resume が 1 回起きてログが残ることがあります。短い間隔で連続実行しないでください。任意のファイル（POSIX レコードロックまたは `flock`）を調べる汎用診断には `CheckLock`（`cp0_lock_probe`、0 未ロック / >0 ロック済み（可能なら保持者 PID）/ -1 エラー）がありますが、UI ロック所有権のプリミティブではありません。C ラッパーは `holder_pid == NULL` を許可し、ネイティブ Windows SDL2 は -1、CMake エミュレーターの Win32/Web HAL stub のみ 0 を返します。`status` がエラーなら、ランタイムディレクトリ（`XDG_RUNTIME_DIR`、`/run/user/<uid>`）の存在・書き込み権限と、別ユーザー実行時に `--lock /run/user/<uid>/<name>` を渡したかを確認してください。

## 7. ビルド失敗のトラブルシューティング

### 7.1 SCons が SDK またはコンポーネントを見つけられない

症状: `project.py`、components、headers が見つからない。

調査:

```bash
cd /home/nihao/w2T/github/launcher/projects/APPLaunch
python3 - <<'PY'
from pathlib import Path
p = Path.cwd()
print('cwd=', p)
print('SDK=', p.parent.parent / 'SDK')
print('ext=', p.parent.parent / 'ext_components')
PY
ls ../../SDK/tools/scons/project.py
ls ../../ext_components/cp0_lvgl
```

APPLaunch の `SConstruct` は自動的に次を設定します。

```python
SDK_PATH = ../../SDK
EXT_COMPONENTS_PATH = ../../ext_components
```

### 7.2 SDL2 / FreeType / libinput 依存関係不足

SDL2 設定は `pkg-config` で `sdl2` と `freetype2` を探し、`input`、`xkbcommon`、`udev` をリンクします。

確認:

```bash
pkg-config --cflags --libs sdl2 freetype2
ldconfig -p | grep -E 'libinput|libxkbcommon|libudev'
```

一般的な Ubuntu/Debian 依存パッケージ名:

```bash
sudo apt-get install scons pkg-config libsdl2-dev libfreetype-dev libinput-dev libxkbcommon-dev libudev-dev
```

### 7.3 クロスコンパイル sysroot 不足

`linux_x86_cross_cp0_config_defaults.mk` は `SDK/github_source/static_lib_v0.0.6` を sysroot として使います。存在しない場合、`SConstruct` は `sdk_bsp.tar.gz` のダウンロードを試みます。ネットワークアクセスが制限されていると失敗します。

確認:

```bash
ls -l ../../SDK/github_source/static_lib_v0.0.6
cat ../../SDK/github_source/static_lib_v0.0.6/version 2>/dev/null || true
```

ダウンロードに失敗する場合は、事前に sysroot を用意するか、ネットワークが利用できる環境で一度ビルドしてキャッシュを作成してください。

### 7.4 ページ追加後にビルドが失敗する

よくある原因:

| Symptom | Cause | Fix |
| --- | --- | --- |
| `PageT not declared` | ページクラス名と登録名が一致しない、または `.hpp` が `generated/page_app.h` に include されていない | `generated/page_app.h` を確認し、scons を再実行 |
| SDL2 build cannot find Linux headers | ページがデバイス専用ヘッダーを直接 include している | デバイス専用コードを `#if defined(__linux__) && !defined(HAL_PLATFORM_SDL)` で囲む |
| Linker cannot find symbols | 新しいページが呼ぶ関数がコンポーネント依存関係に追加されていない | `main/SConstruct` の `REQUIREMENTS`/`LDFLAGS` を確認 |
| Duplicate definition | header-only ページが非 inline のグローバル変数/関数を定義している | クラスメンバー、`static`、`inline` にするか `.cpp` へ移動 |

### 7.5 `generated/page_app.h` 自動生成で作業ツリーが変わる

`generate_page_app_includes.py` はファイル名順に `generated/page_app.h` を生成します。`page_app/*.hpp` を追加または削除した後にビルドすると、このファイルが変更される場合があります。これは期待される挙動ですが、コミット前に diff が意図した include-list 変更だけであることを確認してください。

## 8. `.desktop` 読み込み失敗のトラブルシューティング

### 8.1 ファイルがスキャンされない

確認:

```bash
ls -l /usr/share/APPLaunch/applications
```

要件:

- ファイル名が `.desktop` で終わる。
- 内容に `[Desktop Entry]` を含む。
- 少なくとも `Name=` と `Exec=` が必要。
- 空行と `#` または `;` で始まるコメントはスキップされる。

### 8.2 重複排除でアプリがスキップされた

ログに次が含まれる場合:

```text
applications_load: skip ... (duplicate Exec)
```

既存の固定アプリまたは別の `.desktop` が同じ `Exec` を使っています。`Exec` を一意のコマンドに変更してください。

### 8.3 アイコンが表示されない

`.desktop` の `Icon` フィールドは自動的に `img_path()` を呼ばず、そのまま `panel_set_icon()` へ渡されます。そのため、次を使います。

```ini
Icon=share/images/my_app_100.png
```

絶対パスを使う場合も、デバイス上にファイルが存在し読めることを確認してください。

### 8.4 コマンド実行に失敗した

ターミナルアプリでは、まずコマンドラインで確認します。

```bash
which vim
vim --version
```

非ターミナルアプリでは次を確認します。

```bash
ls -l /usr/share/APPLaunch/bin/my_app
ldd /usr/share/APPLaunch/bin/my_app
sudo -u pi /usr/share/APPLaunch/bin/my_app
```

APPLaunch が root として起動する場合、外部アプリは通常、通常ユーザーへ権限を下げようとします。root が必要なアプリは `run_as_root` を使う固定組み込みエントリとして登録するか、不要な root 権限を避けられるようプログラム権限/グループ権限を調整してください。

## 9. 推奨される問題切り分け順序

1. `git status --short` を実行し、現在の変更範囲を確認します。
2. SDL2 をビルドして実行し、基本的な UI/構文問題を除外します。
3. アセットが `projects/APPLaunch/APPLaunch` とデバイス `/usr/share/APPLaunch` の両方に存在するか確認します。
4. `journalctl --user -u APPLaunch.service -f` を見て起動段階を特定します。
5. `evtest` で入力デバイスとキーコードを確認します。
6. `ps` で外部アプリとプロセスグループを確認します。
7. `/var/lib/applaunch/settings` を確認し、設定トグル、輝度、実行時ユーザー問題を除外します。
8. 最後に `ext_components/cp0_lvgl/src/cp0/` 配下の HAL 層を確認します。framebuffer、keyboard、process、settings、audio 実装が対象です。
