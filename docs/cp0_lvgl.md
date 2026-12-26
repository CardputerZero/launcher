# cp0_lvgl 接口说明

语言：中文（当前页） | [English](cp0_lvgl.en.md) | [日本語](cp0_lvgl.ja.md)

本文是 `ext_components/cp0_lvgl` 的对外接口契约。新增页面或扩展模块可以先按本文调用；定位 bug、修改行为、确认线程和平台差异时，必须继续阅读本目录 `src/` 中的实际实现。设备端和 SDL 端共享信号名字及参数格式，但底层能力可能不同。

## 1. 快速接入

### 头文件

- `include/hal_lvgl_bsp.h`：C++ 信号声明、`cp0_file_path`。
- `include/signal_register_plan.h`：全部 `cp0_signal_*` 的签名清单。
- `include/cp0_lvgl_app.h`：C ABI 的文件系统、网络、进程、电池、背光、时间和 sudo 接口。
- `include/cp0_cpos_defaults.h`：`cpos.conf` 路径与板级编译默认值；配置 getter 的 C ABI 在 `src/cp0_cpos_config.h`。
- `include/cp0_cpos_kv.h`：运行时 KV 数据库 C ABI（增删改查）；实现位于 `src/cp0_cpos_kv.cpp`，依赖 anyany。
- `include/cp0_lvgl_app_runner.hpp`：LVGL runner。
- `include/ui_app_page.hpp`：页面基类和页面启动辅助函数。

信号是 eventpp `CallbackList` 全局对象。请求型信号的参数通常是 `std::list<std::string>`，第一个元素是命令名，最后一个参数是可选回调 `std::function<void(int, std::string)>`。回调约定为 `(code, data)`：`code == 0` 表示成功，负值表示错误；`data` 是命令结果，可能为空、文本、逐行记录或二进制结构体字节。调用方不要假定回调一定在当前线程执行，也不要在回调中抛出异常。

服务必须先由 `cp0_lvgl_init()`（通常由 `cp0_lvgl_run()` 自动调用）初始化。初始化由 Kconfig 的 `CONFIG_CP0_LVGL_INIT_*` 控制，并按 `cp0_init_plan` 顺序安装服务；未启用的服务没有可用实现。重复初始化一般是幂等的，但不要依赖未启用服务的默认行为。

最小请求示例：

```cpp
cp0_signal_wifi_api({"Status"}, [](int code, std::string payload) {
    if (code != 0) return;
    // payload: connected:ssid:ip:signal:ethernet
});
```

应用代码优先使用 `cp0_lvgl_app.h` 的 C 包装函数（例如 `cp0_wifi_status_read`），它们负责参数检查和 wire 格式解码。

## 2. LVGL 和页面接口

### `cp0_lvgl_run`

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

runner 在一个进程中只允许成功运行一次。流程为：`lv_init` -> `after_lvgl_init` -> `cp0_lvgl_init` -> `after_resource_init` -> `setup` -> LVGL timer loop -> `teardown` -> 服务释放。`setup` 返回 false 会触发清理并返回 1；回调抛异常也返回 1。`should_quit` 返回 true 时退出主循环。后台线程或外部事件需要唤醒等待中的 LVGL loop 时调用 `cp0_lvgl_wake()`。

#### 帧钩子（update_gate / before_sleep）

`cp0_lvgl` 本身不实现任何屏幕所有权或 UI 锁。`update_gate` 是中性的通用逐帧门控，在 LVGL 线程上、每次循环开头调用：返回 false 时 runner 置 `LVGL_RUN_FLAGE = 0`、清空待处理按键并睡到下一次唤醒。设备端在 `wake_on_keyboard_input` 开启时阻塞等待键盘或 `cp0_lvgl_wake()`；如果 `pause_retry_ms` 返回正数（例如等待线程创建失败或锁文件持续打不开时返回 1000 ms），则改为等待该毫秒数后重试。`wake_on_keyboard_input` 关闭时设备端固定 200 ms 后重试，不使用 `pause_retry_ms`；SDL 端固定 100 ms 后重试。门控重新打开时，runner 置 `LVGL_RUN_FLAGE = 1` 并设置待整屏重绘标志。runner 还会在按键派发之后、调用 `lv_timer_handler()` 之前再次检查门控，因为输入回调可能阻塞并改变门控状态。`before_sleep` 在 runner 阻塞等待下一个事件之前于 LVGL 线程调用（每次更新之后以及空闲/暂停等待之前），供门控所有者释放其绘制资源。不需要这些钩子的使用方保持为空即可；只有 APPLaunch 用它们实现自己的页面 UI 锁（包括其阻塞 `flock` 的 C2 唤醒等待线程；该线程通过 `main.cpp` 注入的回调调用 `cp0_lvgl_wake()`，`cp0_lvgl_wake()` 只 post semaphore），其他基于 `cp0_lvgl` 的程序不得用它们来锁屏。钩子抛出的异常会被捕获并记录日志（`update_gate` 抛异常按 true 处理）。

runner 刷新（C4）：首帧是 runner 唯一一次同步 `lv_refr_now()`（且仅在 runner 非 idle 时执行）。暂停后恢复、idle 等待和 `LV_NO_TIMER_READY` 都只设置 `pending_full_repaint`；下一活跃轮次调用 `request_full_repaint()`，即 `lv_obj_invalidate(lv_screen_active())` 加 `lv_timer_ready(lv_display_get_refr_timer())`，使整屏重绘在 `lv_timer_handler()` 内、LVGL timer 启用时执行。不要在 runner 循环中于 idle 或 timer 禁用时同步渲染。（该契约由 `projects/APPLaunch/tests/test_runner_refresh_contract.py` 固定。）

### 页面

- `AppPageRoot`：拥有一个 LVGL screen 和 input group；用 `screen()`、`input_group()` 访问。
- `AppPage`：标准页面，包含内容区 `ui_APP_Container` 和顶部栏。
- `AppPageWithBottomBarLayout`：额外提供 `ui_BOTTOM_Container`。
- `cp0_lvgl_start_app_page(AppPageRoot&)`：加载已有页面并绑定 keypad/encoder 输入组。
- `cp0_lvgl_start_app<PageT>(args...)`：构造、加载并返回 `std::unique_ptr<PageT>`。

页面对象必须在 LVGL 线程创建和销毁。页面析构前不要手动删除其 root screen；基类负责 LVGL 对象生命周期。顶部栏固定高度为 `AppPageRoot::kTopBarHeightPx`（20 px）。

## 3. C ABI 公共接口

声明集中在 `include/cp0_lvgl_app.h` 和 `include/hal_lvgl_bsp.h`；`cpos.conf` 的 getter 单独声明在 `src/cp0_cpos_config.h`，运行时 KV 数据库的接口单独声明在 `include/cp0_cpos_kv.h`。`cp0_lvgl_init()` 负责按 Kconfig 初始化服务；通常由 runner 调用一次，不要在服务运行后重复手动初始化。除特别说明外，返回 0 表示成功，负值表示失败；字符串输出均要求调用方提供有效缓冲区。

### 路径和文件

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

`cp0_file_path_c` 将逻辑资源名解析为平台路径；常用键包括 `applications`、`appstore_exec`、`calculator_exec`、`adb_helper`、`launcher_settings`、`oobe_marker`、`home_dir`、`keyboard_device`、`keyboard_map`，以及 `share/images/`、`share/audio/`、字体资源。C++ 可用 `std::string cp0_file_path(std::string)`。`keyboard_device` 每次调用都会重新解析，返回的 `const char *` 在下一次同线程查询时会被覆盖；需要保留时请复制为 `std::string`。

`cp0_external_keyboard_config_enabled` 读取配置 key `external_keyboard`，只有精确值为 `"1"` 时返回 `1`；配置缺失、取值非法或读取失败时返回 `0`（关闭）。配置服务已初始化时返回其中的实际配置值；未初始化时，设备构建会回落到桌面用户的 `~/.config/cardputerzero/config.json`，并约每秒刷新一次该缓存值，SDL 构建返回默认关闭。SDL 键盘后端不使用这个开关，主机键盘输入不受影响。

返回的 C 字符串属于当前线程的缓存，不要释放；需要长期保存时立即复制到自己的缓冲区或 `std::string`。

目录 watcher 的句柄只可交给同一组 `start/poll/stop` 使用；`poll` 返回非负事件状态，非法或已停止句柄返回负值。`cp0_dir_list` 将目录项写入调用方数组并通过 `out_count` 返回数量。

### `cpos.conf` 硬件配置

设备侧板级硬件参数可通过 `/usr/share/APPLaunch/etc/cpos.conf` 覆盖；该文件可选、默认不预置安装。格式为扁平点分 `key=value`（`#`/`;` 整行注释、空白裁剪、重复键后者覆盖、未知/非法行忽略、最大 64 KiB、仅常规文件）。优先级为 `环境变量 > cpos.conf 显式键 > 编译默认值`，其中环境变量始终最高（即使 `cpos.conf` 显式设置了同名键）；环境变量只覆盖 `input.*` 和 `framebuffer.device`（`APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE`、`LV_LINUX_KEYBOARD_MAP` > `APPLAUNCH_LINUX_KEYBOARD_MAP`、`LV_LINUX_FBDEV_DEVICE` > `APPLAUNCH_LINUX_FBDEV_DEVICE`），`backlight.*` 与 `power.*` 没有环境变量覆盖。`input.keyboard_device` 与 `framebuffer.device` 支持多候选：环境变量值原样短路不探测且优先级最高；未设置时，`cpos.conf` 显式值用逗号分隔并按存在性探测首个命中；都未设置时探测编译默认候选。编译默认候选列表（键盘/framebuffer/背光）在 `include/cp0_cpos_defaults.h` 中用换行（`\n`）分隔，`cpos.conf` 内的候选值仍用逗号；默认键盘候选覆盖旧板 I2C 与 CardputerQ SPI，使同一配置/默认值可跨机型复用。

配置在首次访问任一硬件参数时**懒加载一次**并持有只读快照，运行期间不重读；文件不存在或键缺失时使用 `include/cp0_cpos_defaults.h` 的编译默认值，且程序**不会写出**该文件。

C ABI 仅在 `src/cp0_cpos_config.h` 声明（供 C 源使用）：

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
const char *cp0_cpos_framebuffer_device(void);   /* 有序候选解析后的最终路径 */
size_t cp0_cpos_backlight_device_count(void);
const char *cp0_cpos_backlight_device_at(size_t index);
int cp0_cpos_extport_gpio(const char *name, cp0_cpos_power_gpio_t *out);
```

- `input.keyboard_device` / `input.keyboard_map`：键盘 evdev 节点（支持逗号候选）与 keymap 路径。候选来自 `cpos.conf` 的 `input.keyboard_device`（逗号分隔）或编译默认 `CP0_CPOS_DEFAULT_KEYBOARD_DEVICES`（`\n` 分隔），旧板 I2C `/dev/input/by-path/platform-3f804000.i2c-event` 优先、CardputerQ SPI `/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event` 次之。运行时键盘解析器（`cp0_keyboard_device.{c,h}`）通过 `cp0_cpos_keyboard_device_candidate_count()` / `cp0_cpos_keyboard_device_candidate_at()` 读取这份候选列表，并使用 `APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE` 的显式覆盖；节点晚出现时每 2 s 重试，被 libinput 拒绝的候选会回退到下一个候选。`cp0_cpos_keyboard_device()` 是配置层的静态快照 getter（首个存在候选，均不存在取第一候选），不承担运行时重试；`commount.c` 只导出显式环境变量覆盖，`cp0_lvgl_keyboard.c`、`cp0_external_app_runner.cpp` 和 `cp0_file_path("keyboard_device")` 都实时调用运行时解析器。keymap 缺省为 `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map`。
- `framebuffer.device`：显式 framebuffer 路径，也可写逗号候选（首个存在者生效）；缺省按原自动探测顺序：`/dev/fb_lcd`（第一候选）→ `/proc/fb` 中含 `st7789`（如 `fb_st7789v`）的 `/dev/fb<N>` → `/dev/fb0`（剩余默认候选），均不存在时取 `/dev/fb_lcd`。默认候选列表 `CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES`、`/proc/fb` 路径与面板 token 宏在 `include/cp0_cpos_defaults.h`；`/proc/fb` 探测由 resolver 完成（`parse_proc_fb_panel_device()`/`find_proc_fb_panel_device()`），显式配置或环境变量会短路该探测。该值同时用于面板 blank、截图与 RPC 截帧。
- `backlight.device` / `backlight.devices`：单路径或逗号分隔候选，`backlight.devices` 优先；缺省候选顺序为旧板 `/sys/class/backlight/backlight` 在前、CardputerQ 新 SPI `/sys/class/backlight/4a80000.spi:spidev@0:backlight` 在后；首个存在者生效（仅一个节点存在时行为与顺序无关）。
- `power.ext5v.*` / `power.grove5v.*` / `power.grove5v_iic.*` / `power.qwiic.*`：`chip`（`/dev/gpiochipN` 或芯片 name/label，如 `m5io-hub-gpio`）、`line`（数字偏移或 line 名，如 `13`/`HAT_EN`）、`active_low`（`0`/`1`/`true`/`false`）、`led`（LED brightness sysfs 路径，留空禁用 LED 路径）；缺省按 `/proc/cardputerzero_hw_id`（旧板）→ `/sys/bus/platform/drivers/m5io-hub-gpio`（CardputerQ，四路 `ext_5v_out`/`grove_5v_out_uart`/`grove_5v_out_iic`/`qwiic_out`）→ 旧 `gpiochip0` fallback 自动选择。

默认候选已覆盖 CardputerZero/CardputerQ；`input.keyboard_device`、`framebuffer.device`、`backlight.*` 在 `cpos.conf` 中支持逗号候选（编译默认列表用 `\n` 分隔），同一份 `cpos.conf` 可跨机型复用（缺失/未知键逐项回退）。

完整键表、格式、示例与排障见 [cpos-config.md](cpos-config.md)。

### 运行时 KV 数据库

`src/cp0_cpos_kv.cpp` 维护进程级全局 KV 数据库（`std::unordered_map<std::string, any>`，值由 anyany 的 `any` 保存），`include/cp0_cpos_kv.h` 导出线程安全的 C ABI 供 cp0_lvgl 内各模块及调用方全局使用。数据库变量与锁都定义在 cpp 内，进程启动后为空，不会自动从 `cpos.conf` 或 `config.json` 加载；`cp0_lvgl` 的 Kconfig 依赖 `ANYANY_ENABLED` 并 `select ANYANY_SRC_ENABLED`，构建时 `REQUIREMENTS` 链接 `anyany`。

- key 为非空字符串（建议沿用点分约定，如 `wifi.ssid`）；`set_*` 为 upsert，新增或覆盖 key 及其类型。
- C ABI 支持 `bool`、`int64_t`、`double`、`std::string`；内部 map 可以保存其他 C++ 类型，`cp0_cpos_kv_type()` 对它们返回 `CP0_CPOS_KV_TYPE_OTHER`。
- 增/改：`cp0_cpos_kv_set_int(key, value)`、`set_int64`、`set_double`、`set_bool(key, 0|1)`、`set_str(key, value)`；非法参数（空 key、`set_str` 的 `value == NULL`）返回 0，成功返回 1。
- 查：`cp0_cpos_kv_has(key)`、`cp0_cpos_kv_type(key)`、`cp0_cpos_kv_count()`；`get_int/int64/double/bool(key, fallback)` 在 key 缺失或类型不匹配时返回 fallback（`get_double` 也接受整数）；`get_str(key, fallback, out, out_size)` 成功返回 0，失败返回 -1 并写入 fallback（缓冲不足时写入截断值）。
- C++ 扩展（`#ifdef __cplusplus`）：`cp0_cpos_kv_set_any(key, any)` 可存入任意可拷贝的 C++ 类型，`cp0_cpos_kv_get_any(key, any&)` 取回 `any`，`cp0_cpos_kv_get_value<T>(key, out)` 按精确类型取回；这类 key 的 `cp0_cpos_kv_type()` 返回 `CP0_CPOS_KV_TYPE_OTHER`，标量 getter 会忽略它们，`set_any` 拒绝空 `any`。
- 删：`cp0_cpos_kv_remove(key)` 返回 1/0，`cp0_cpos_kv_clear()` 清空。
- 变更通知（事件总线）：`src/cp0_cpos_kv.cpp` 内另有一个进程级变更总线 `cp0_cpos_kv_event_bus_t`（内部是 `eventpp::EventDispatcher<std::string, void(const cp0_cpos_kv_event_t &)>`，事件键即 KV key；空串 `""` 是代表所有 key 的通配事件键，永远不会是合法 KV key）。值本身仍是 `any`，发布器按 key 存放在总线里，而不是塞进 map 的 value。
  - 每次成功的 `set_*` 都发布 `CP0_CPOS_KV_EVENT_SET`（值未变也发布）；`remove` 成功删除已存在的 key 时发布 `CP0_CPOS_KV_EVENT_REMOVE`；`clear()` 对每个被删除的 key 各发布一次 `REMOVE`（空库不发布）。事件只携带 `key`、`type` 以及变更前后的值类型 `previous_type`/`current_type`，不携带值快照，监听器应通过 `get_*()` 读取当前值。
  - C ABI：`cp0_cpos_kv_subscribe(key, listener, user_data)` 订阅单个 key，`key == NULL` 订阅全部 key，返回非 0 订阅 id；`cp0_cpos_kv_unsubscribe(id)` 取消订阅（成功 1、未知 id 0）。
  - C++：`cp0_cpos_kv_event_bus()` 返回这条线程安全总线（`cp0_cpos_kv_event_bus_t`，接口沿用 `appendListener`/`removeListener`/`hasAnyListener`，内部包着一个 `eventpp::EventDispatcher`）；订阅精确 key 用该 key，订阅全部 key 用 `""`。C 订阅与 C++ 监听器共用同一条总线和同一个通配通道。
  - 监听器在写入线程上同步执行，且存储锁已在发布前释放，因此回调内可以安全地调用任意 KV API（包括再次写入、`remove`、`subscribe`/`unsubscribe`）；同一事件先通知精确 key 监听器，再通知通配监听器。发布时先在内部锁下对精确 key 和通配监听器做快照，再在锁外逐个调用：发布开始后新增的监听器从下一次发布才生效，轮到之前已被移除的监听器会被跳过，已经在执行中的回调不会等待；不同写线程的监听器可能并发执行。`event` 及其 `key` 只在回调期间有效；每个监听器抛出的异常会被捕获并丢弃（写入结果不受影响，其余监听器继续执行）。回调不在 LVGL 线程时，UI 更新需自行切回 LVGL 线程。
- 全部接口内部加锁，支持多线程并发调用；`get_*` 返回副本/写入调用方缓冲，不暴露内部指针。

### 键盘输入

`include/keyboard_input.h` 提供暂停、恢复和页面接管时共用的键盘队列接口：

```c
void cp0_keyboard_set_external_handover(bool active);
void cp0_keyboard_resume_from_handover(void);
bool cp0_keyboard_take_discarded_shift(void);
void cp0_keyboard_discard_pending_events(void);
```

- `cp0_keyboard_set_external_handover(true)` 在页面交给外部程序时调用：复位 ESC 看门狗状态，并抑制接管期间及接管前已按住 ESC 的重复/松开事件继续更新它；调用 `false` 后如果 runner 还没恢复 `LVGL_RUN_FLAGE=1`，恢复瞬间窗口内的按键仍被抑制，恢复后新按下的 ESC 仍照常更新。显式启动外部应用时保持 `false`，自动化注入的 ESC 状态继续生效。
- `cp0_keyboard_resume_from_handover()` 在 runner 恢复 `LVGL_RUN_FLAGE=1` 后调用，结束接管后的恢复抑制窗口，使恢复后即使先启动显式外部应用且没有新按键到达，自动化注入的 ESC 状态也能更新。若未调用，恢复窗口内下一次在 `LVGL_RUN_FLAGE=1` 时推入的按键也会结束该窗口。
- `cp0_keyboard_take_discarded_shift()` 读取并清除“暂停或清队列时丢弃了 Shift 按下/松开”的标志；返回 `true` 时调用方应清除终端的粘滞 Shift 状态。
- `cp0_keyboard_discard_pending_events()` 丢弃平台窗口层排队的键盘/文本/鼠标事件但保留窗口关闭/退出事件；设备端和 SDL 后端同时清除 LVGL 键盘和指针输入设备的按下/活动对象状态，并向被按下的对象发送 `LV_EVENT_INDEV_RESET`；SDL 后端还清除 SDL 鼠标驱动的按下状态，避免恢复后的第一次按键被当成持续按住或鼠标卡在按下状态。

### 网络和 Wi-Fi

```c
int cp0_network_list(cp0_netif_info_t *entries, int max_entries, int *out_count);
int cp0_wifi_status_read(cp0_wifi_status_t *status);
int cp0_wifi_scan(cp0_wifi_ap_t *entries, int max_entries);
int cp0_wifi_connect(const char *ssid, const char *password);
int cp0_wifi_connect_hidden(const char *ssid, const char *password);
int cp0_wifi_profile_forget(const char *ssid);
int cp0_wifi_profile_exists(const char *ssid);
int cp0_wifi_disconnect_active(void);
int cp0_wifi_radio_enabled(void);
int cp0_wifi_radio_set_enabled(int enabled);
```

`cp0_wifi_scan` 返回 AP 数量；失败返回 `CP0_WIFI_ERROR_*`（`INVALID=-1`、`RADIO_OFF=-2`、`AUTH=-3`、`NOT_FOUND=-4`、`IP_CONFIG=-5`、`SERVICE=-6`、`TIMEOUT=-7`）。`signal` 通常是 RSSI dBm，旧后端可能返回 0..100。`cp0_wifi_profile_exists` 和 `cp0_wifi_radio_enabled` 返回后端整数状态，调用方应按实际平台处理。

### 进程和系统

```c
int cp0_process_exec_blocking(const char *exec_path, int keep_root);
cp0_pid_t cp0_process_spawn(const char *exec_path, int keep_root);
void cp0_process_stop(cp0_pid_t pid);
int cp0_process_check_lock(const char *lock_path, int *holder_pid);
void cp0_process_kill(int pid, int grace_ms);
void cp0_system_shutdown(void);
void cp0_system_reboot(void);
int cp0_process_run_argv(const char *const *argv, int background);
int cp0_process_capture_argv(const char *const *argv, char *out, int out_size);
```

`keep_root` 和 `background` 使用 0/1。`grace_ms` 最大 300000，`DelayMs` 信号参数也有同样上限。`cp0_process_run_sudo` 已 deprecated，必须改用异步 sudo 接口。外部应用执行前应使用 `cp0_desktop_exec_is_safe` 检查。

`cp0_process_check_lock(path, holder_pid)`（以及进程信号 `CheckLock path`）用于探测锁文件是否被 POSIX 记录锁或 BSD `flock`（APPLaunch 页面 UI 锁协议）持有。返回/回调 code：`0` 未锁；`>0` 已锁——能发现持有者时 `holder_pid`/回调 data 为持有者 PID，否则 `holder_pid` 为 `0` 且 code 为 `1`（已知 PID 时仍按历史 `F_GETLK` 行为返回 PID 作为 code）；`-1` 错误（path 为 null/空、open/fstat/探测失败、非常规文件、探测不支持）；C 包装 `cp0_process_check_lock(path, NULL)` 允许只探测并丢弃 PID（返回 code 不变），只有 `cp0_lock_probe::probe_lock` / `cp0_process_lifecycle::check_lock` 对 null `holder_pid` 返回 `-1`。`cp0_process_lifecycle::check_lock` 委托 `cp0_lock_probe::probe_lock`：以 `O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW` 打开（EACCES/EROFS 时回退 `O_RDONLY`，并带 `O_NONBLOCK`；仅接受常规文件），先用 `F_GETLK` 检查 POSIX 记录锁，再短暂取放 `LOCK_EX` 探测 `flock`，持有者 PID 通过 `F_GETLK` 或 Linux `/proc/locks` 尽力获取（macOS 可探测 `flock`，但没有 `/proc/locks`，PID 报 `0`）。关闭探测 fd 可能释放调用者自己在该文件上的 POSIX 记录锁；`CheckLock` 只是诊断探测，不是所有权原语，`cp0_lvgl` 仍不实现 UI 锁。SDL 后端委托同一探测；原生 Windows SDL2 SCons 配置会编译 probe/lifecycle 并由 SDL HAL 委托，因此返回 `-1`；只有 CMake 模拟器的 Win32 HAL stub（`cp0_hal_stubs_win32.c`）和 Web HAL stub（`cp0_hal_stubs_web.c`）返回 `0`（未锁）。

### sudo

```c
int cp0_sudo_run_argv_async(const char *const *argv,
    cp0_sudo_callback_thread_t callback_thread,
    cp0_sudo_output_cb_t output_cb, cp0_sudo_complete_cb_t complete_cb, void *user);
int cp0_sudo_run_shell_async(const char *command,
    cp0_sudo_callback_thread_t callback_thread,
    cp0_sudo_output_cb_t output_cb, cp0_sudo_complete_cb_t complete_cb, void *user);
int cp0_sudo_run_argv_async_ex(const char *const *argv,
    cp0_sudo_callback_thread_t callback_thread,
    cp0_sudo_output_cb_t output_cb, cp0_sudo_complete_cb_t complete_cb, void *user,
    int auth_timeout_ms, int exec_timeout_ms, uint64_t *request_id);
int cp0_sudo_cancel(uint64_t request_id);
int cp0_sudo_queue_password(const char *password);
```

`CP0_SUDO_CALLBACK_LVGL` 将输出/完成回调投递到 LVGL 线程，`CP0_SUDO_CALLBACK_WORKER` 在 worker 线程直接调用。输出按顺序在完成前送达，LVGL 输出有有界背压，回调必须快速返回。完成结果为 `CP0_SUDO_RESULT_SUCCESS`、`AUTH_FAILED`、`EXEC_FAILED`、`CANCELLED` 或 `TIMED_OUT`，同时提供进程退出码。`cp0_sudo_cancel` 可重复调用；未知或过期 request id 返回 `-ENOENT`。密码不会通过普通日志输出；调用者负责避免在 UI 状态中保存明文。

### 电池、背光和时间

```c
cp0_battery_info_t cp0_battery_read(void);
int cp0_bq27220_calibrate(int command_index);
int cp0_backlight_read(void);
int cp0_backlight_max(void);
int cp0_backlight_write(int val);
void cp0_time_str(char *buf, int buf_size);
int cp0_time_set(const char *timestamp);
int cp0_time_ntp_get(void);
int cp0_time_ntp_set(int enable);
```

`cp0_battery_read` 只读后台缓存，不触发硬件 I/O；`valid == 1` 才可使用数据。电池字段单位：电压 mV、电流 mA、温度 0.1 C、容量 mAh、`soc` 为百分比。`cp0_time_set` 格式必须为 `YYYY-MM-DD HH:MM:SS`；手动 RTC 设置要在 NTP 关闭时才可持久化。`cp0_backlight_write` 会限制在 0..max。设备侧背光 sysfs 设备默认按顺序解析：先 `/sys/class/backlight/backlight`（旧板/通用），不存在时回退到 `/sys/class/backlight/4a80000.spi:spidev@0:backlight`（CardputerQ SPI 屏背光）；候选列表可由 `cpos.conf` 的 `backlight.devices`/`backlight.device` 覆盖（见上节）。两者都不存在时 `cp0_backlight_read` 返回 -1、`cp0_backlight_max` 返回 100、`cp0_backlight_write` 返回 -1。SDL/web/win32 后端不访问 sysfs，保持 stub 行为。

### 其他 C 接口

- `cp0_network_default_info_read` / `cp0_eth_info_read`：读取 IPv4、gateway、MAC。
- `cp0_account_info_read`：读取当前 user 和 hostname。
- `cp0_system_apt_update_background`、`cp0_system_update_launcher_background`：启动后台更新。
- `cp0_desktop_exec_is_safe`：返回安全检查结果并写入原因。

## 4. `cp0_signal_*` 完整用法

以下命令中的 `args` 都是 `std::list<std::string>`，命令名位于第 0 个元素。除单向信号外，回调签名统一为 `void(int code, std::string data)`。

### 音频信号

#### `cp0_signal_audio_play(std::string path)`

单向播放文件路径，不回调结果。`cp0_signal_system_play(std::string name)` 播放系统音效名；名称可以是平台的三个索引音效，也可以先通过 `RegisterSystemSounds` 注册的名称。

#### `cp0_signal_audio_cap(bool enable)`

单向开始/停止录音。需要状态回调、波形和停止播放时使用 `cp0_signal_audio_setup`：

| args | 作用 |
| --- | --- |
| `{"set_callback"}` | 设置录音/播放状态回调；后续无 callback 的状态也发到该回调 |
| `{"set_waveform"}`、`{"set_waveform","0"}` | 开启/关闭波形回调；也接受 `on/off/true/false` |
| `{"stop_play"}` | 停止当前播放 |

#### `cp0_signal_audio_api(args, cb)`

| 命令 | 参数 | 成功 data/行为 |
| --- | --- | --- |
| `PlayFile`, `Play` | 文件/资源名 | `play start\n` |
| `PlayPause`, `PlayContinue`, `PlayEnd` | 无 | 暂停、继续、停止 |
| `Cap`, `CapPause`, `CapContinue`, `CapEnd` | 无 | 录音开始、暂停、继续、停止 |
| `CapFileSave` | 输出文件 | 保存录音 |
| `SetCallback` | 无 | 设置状态回调 |
| `Preload` | 无 | 预加载音频混音客户端（首次调音量前调用可避免加载延迟）；data 为 ok |
| `VolumeRead` | 无 | data 为 0..100 音量 |
| `DefaultSink` | 无 | 成功时 data 为默认 sink 名称；SDL 后端没有真实 sink，返回 code=-1 且 data 为空 |
| `VolumeWrite` | 0..100 | data 为实际值 |
| `MuteRead` | 无 | data 为 0/1 |
| `MuteToggle` | 无 | data 为切换后的 0/1 |
| `SetSystemSoundNames` | 最多 3 个名称 | 重置平台索引音效名 |
| `RegisterSystemSounds` | 1..32 个名称 | 追加应用音效名 |
| `SystemSoundPlay` | 索引 0..2 | 播放索引音效 |
| `SystemSoundSuspend` | 无 | 请求释放系统音效引擎：队列与播放清空后关闭输出流（锁屏/熄屏省电）；不会打断紧随其后的提示音 |
| `SystemSoundPrepare` | 无 | 重新打开并预热系统音效播放器（锁屏解除后调用） |
| `SystemSoundEnable` | 可省略，或 0/1、on/off 等 | data 为当前 0/1 |

`Play` 的无分隔文件名按资源路径解析；`PlayFile` 按原始路径处理。无 callback 时通常使用 `set_callback` 设置的状态回调。播放/录音错误会返回负 code 和说明文本。

系统音效引擎在 `SystemSoundSuspend` 之前、以及队列非空或仍有音效播放时不会释放输出流；只有显式 suspend 后、队列和播放都清空约 10 秒才关闭。锁屏/熄屏时先 `SystemSoundSuspend` 再播放锁屏提示音是受支持的顺序，提示音不会被截断。不要在应用仍在前台时释放引擎：重新打开输出流时 sink/codec 的恢复可能超过预热时间，会吞掉很短的提示音（例如 40ms 的按键音）。

### PTY：`cp0_signal_pty_api(args, cb)`

| 命令 | 参数 | data/code |
| --- | --- | --- |
| `Open` | `可执行文件 [columns] [rows] [argv...]` | 成功 data 为数字句柄；默认 80x24 |
| `Read` | `句柄 [max_read]` | code 为读取字节数，data 为原始字节；默认 4096，最大 1 MiB；无数据为 code=0 |
| `Write` | `句柄 数据` | code 为写入字节数 |
| `Resize` | `句柄 columns rows` | 成功 code=0 |
| `CheckChild` | `句柄` | code=0 运行中，code=1 已结束，data 为退出码 |
| `Close` | `句柄` | 关闭并回收子进程 |

句柄是模块内部注册的非零数字字符串，不是 PID。Linux PTY 子进程默认设置 `TERM=vt100`，并可能按 `run_as_user` 配置降权。关闭/模块反初始化会杀死仍存活的子进程。

### 配置：`cp0_signal_config_api(args, cb)`

配置文件为 `$HOME/.config/cardputerzero/config.json`，最多 64 项；key 最大 63 字节，value 最大 255 字节。

| 命令 | 参数 | 结果 |
| --- | --- | --- |
| `Init` | 无 | 重新加载，data=`ok` |
| `Save` | 无 | 原子保存，data=`ok` |
| `GetInt` | `key fallback` | data 为整数 |
| `SetInt` | `key value` | data=`ok`，仅修改内存 |
| `GetStr` | `key fallback` | data 为字符串 |
| `SetStr` | `key value` | data=`ok`，仅修改内存 |
| `SetManyAndSave` | `key value [key value...]` | 成功才同时提交并保存 |

`SetInt/SetStr` 后必须调用 `Save` 才持久化；事务参数必须成对且至少一对。

### 文件系统：`cp0_signal_filesystem_api(args, cb)`

命令：`Path logical_name`（解析路径）、`DirList path`、`DirListDetail path`、`Exists path`、`ReadFile path [max_bytes]`、`EnsureDirForUser path`、`Touch path`、`Remove path`、`WatchStart path`、`WatchPoll handle`、`WatchStop handle`。成功的 `Exists` data 为 `1/0`；`WatchStart` data 为句柄；`WatchPoll` data 为轮询结果；目录列表为编码后的逐行记录。路径不能为空且不能包含 NUL；未知命令 code=-2。

### Wi-Fi：`cp0_signal_wifi_api(args, cb)`

命令：`Status`、`Scan [limit]`（0..32）、`Connect ssid [password]`、`ConnectHidden ssid [password]`、`Disconnect`、`ProfileForget ssid`、`ProfileExists ssid`、`ProfileDisconnectActive`、`RadioEnabled`、`RadioSetEnabled on|off|1|0|true|false`。`Status` data 为 `connected:ssid:ip:signal:ethernet`；`Scan` 每行是 `ssid:signal:security:in_use:saved`，字段中的 `\\`、`\:`、`\n`、`\r` 已转义。推荐使用 C 包装函数解码。

### 蓝牙：`cp0_signal_bt_api(args, cb)`

常规查询/扫描命令：`BtStatus`、`BtList [max=16]`、`BtConnectedList [max=16]`、`BtScan [max=16]`。控制命令：`BtReset`、`BtPower 0|1`、`BtAlias name`、`BtDiscoverable 0|1`、`BtDiscoveryStart`、`BtDiscoveryStop`、`BtPair address`、`BtCancelPairing address`、`BtConnect address`、`BtDisconnect address`、`BtRemove address`。address 必须是 `XX:XX:XX:XX:XX:XX`；列表每行是 `address\trssi\tconnected\tpaired\ttrusted\tname`；状态是 `powered\taddress\tdiscoverable\talias`。`BtScan`、配对和连接操作的最终回调可能异步到达。

rfkill 状态与解除命令（均无参数，拒绝附带设备类型或其他参数）：`BtRfkillStatus` 只读扫描 `/sys/class/rfkill/rfkill*/type` 中类型为 `bluetooth` 的控制器及其 `soft`/`hard` 文件，不依赖固定 rfkill 编号，也不解析本地化 `rfkill list` 文本。成功回调 `(0, "unblocked"|"soft"|"hard"|"mixed")`；同一控制器同时软硬阻塞时记为 `hard`，多个控制器状态不一致时为 `mixed`；无匹配控制器返回非零 `no-device`，读取失败返回非零 `read-failed`，未知状态不会当作 `unblocked`。`BtRfkillUnblock` 仅在状态为 `soft` 时执行固定 argv `/usr/sbin/rfkill unblock bluetooth`（不拼接 shell、3 秒上限、可被重置/退出取消、对相同代次的重复请求去重）；`hard` 返回 `hard-blocked`，`mixed` 返回 `mixed` 且绝不自动广播解除，`unblocked` 幂等成功；命令退出 0 后会再次读取 sysfs 确认变为 `unblocked`，否则返回非零错误。失败原因还包括 `permission-denied`、`command-missing`、`timeout`、`cancelled`（以及通用 `unblock-failed`）；成功回调 `(0, "")`。rfkill 请求由独立执行器处理，不依赖 BlueZ 连接或已出现的适配器；BlueZ `BtReset` 会取消在途和排队的 rfkill 请求，并在重置完成前拒绝新请求。命令执行和回调可能在工作线程到达，UI 必须 marshal 回自身事件循环；SDL 后端的这两个命令只返回可注入结果，不产生系统副作用。

APPLaunch 在启动时把设备树 `/sys/firmware/devicetree/base/compatible` 的兼容列表与板型枚举缓存到 `cp0_cpos_kv`（`board.compatible`、`board_type`；首条 `arduino,imola` 为 CardputerQ，`raspberrypi,0-compute-module` 为 CardputerZero，缺失或未知值默认 CardputerZero；见 `09-packaging-deployment-and-systemd` 文档），之后的平台判断只读缓存枚举。仅当 `launcher_platform::inspect_product_platform()` 从 `board_type` 缓存判定为 `CardputerZero` 时，打开蓝牙页才自动发起一次异步 `BtRfkillUnblock`；`CardputerQ` 保持开页只读并只展示阻塞提示。显式用户开关在 Q 上走安全序列：先读 rfkill，仅 `soft` 时解除后再写 Powered，`hard`/`mixed` 明确拒绝；Zero 保留直写行为。Q 启动恢复在 `BtRfkillUnblock` pending 期间仍检查 15 秒恢复截止时间：回调丢失或晚于截止到达时按 `timeout` 失败并有界退出，截止后不再写 Powered。

长操作可使用会话命令：`BtSessionInit`（返回非零 session id）、`BtSessionDeinit id`、`BtStatusGet id`、`BtConnectedListInit id`、`BtConnectedListGet id`、`BtConnectedListDeinit id`、`BtScanOn id`、`BtScanOff id`。`BtScanOn` 会在后台线程持续扫描，通常每 3 秒回调一次；不用时必须 `BtScanOff` 后再销毁会话。

### 蓝牙 Agent：`cp0_signal_bt_agent`

签名：`(uint64_t id, std::string method, std::string device, std::string value, std::function<void(bool accepted, std::string text)> reply)`。请求来自 BlueZ worker 线程，UI 必须切到自己的 LVGL/event loop 后显示确认框，再调用 `reply`。`method` 可能是 `RequestConfirmation`（value 为 passkey）或 PIN/UUID 相关请求；没有 UI 订阅者时后端会拒绝不安全请求。reply 必须最终调用一次。

### 设置：`cp0_signal_settings_api(args, cb)`

命令：`BacklightRead`、`BacklightMax`、`BacklightWrite value`、`Log topic message`、`TimeStr`、`GpioSet name 0|1`、`GpioGet name`。GPIO 名支持 `GROVE5V`/`extport_usb`/`grove_5v_out_uart`、`EXT5V`/`extport_5vout`/`ext_5v_out`、`GROVE5V_IIC`/`grove_5v_out_iic`、`QWIIC_OUT`/`qwiic_out`、`BACKLIGHT`。背光读写返回整数；`TimeStr` 返回 `HH:MM`；GPIO 读返回 `0/1`。

### 进程：`cp0_signal_process_api(args, cb)`

命令和参数：`ExecBlocking executable keep_root`、`Spawn executable keep_root`、`Stop pid`、`CheckLock path`、`Kill pid grace_ms`、`RunArgv background argv...`、`RunSudo password argv...`（旧接口，禁止新增使用）、`CaptureArgv argv...`、`AdbStatus`、`DesktopExecIsSafe executable`、`Shutdown`、`Reboot`、`DelayMs milliseconds`。`Spawn` data 为 PID；`CaptureArgv` data 为 stdout；`AdbStatus` data 为 `adbd=active|inactive` 和 `enabled=enabled|disabled` 两行。`CheckLock path` 的回调 code 为 `0` 未锁、`>0` 已锁（能发现时为持有者 PID，否则为 `1`）、`-1` 错误；data 为持有者 PID 的十进制文本（未知为 `0`）；它同时检测 POSIX 记录锁与 BSD `flock`。

### OS 信息和时间：`cp0_signal_osinfo_api` / `cp0_signal_timedate_api`

两者由同一个 OS info 服务处理。命令：`NetworkDefaultInfoRead`、`EthInfoRead`（data 三行 IPv4/gateway/MAC）、`NetworkList`（每行 iface、IPv4、netmask、is_up，以 tab 分隔）、`AccountInfoRead`（user 和 hostname 两行）、`TimeSet timestamp`、`LocalTime`（`year,month,day,hour,minute,second`）、`RandomU32`、`NtpGet`、`NtpSet 0|1`、`AptUpdateBackground`、`UpdateLauncherBackground`。

### 电池和截图

- `cp0_signal_bq27220_api(args, cb)`：`Read` 返回编码后的 `cp0_battery_info_t`；`Calibrate index` 执行校准命令，当前有效索引为 0..3。推荐 `cp0_battery_read` / `cp0_bq27220_calibrate`。
- `cp0_signal_screenshot_api(args, cb)`：`Save directory` 将当前 framebuffer 保存为 BMP，成功 data 为完整文件路径。设备端支持 16/32 bpp；SDL 端可能采用模拟实现。
- `cp0_signal_battery_pub(std::function<void()> callback)`：触发一次电池发布。当前后端会读取缓存并向活动 LVGL screen 发送电池事件，传入的 callback 参数仅为信号签名兼容而保留，不要把它当作订阅注册接口；调用应发生在 LVGL 线程，避免阻塞。

### 摄像头：`cp0_signal_camera_api(args, cb)`

命令：`Open [width] [height]`、`Start [width] [height]`、`Close`、`Stop`、`Capture [path] [width] [height]`、`Photo [path] [width] [height]`、`Status`、`SetCallback`、`SetFrameCallback`、`ZoomIn`、`ZoomOut`、`Pan dx dy`。默认尺寸 320x150。`Status` code=0 表示 streaming，code=1 表示 stopped；不支持 libcamera 时返回 -10。帧回调属于后端线程语境，UI 使用前必须转发到 LVGL 线程；关闭摄像头会清除两个 callback。

### 声卡：`cp0_signal_soundcard_api(args, cb)`

命令：`ListCards`（`/proc/asound/cards` 编码）、`ListControls card_index`、`GetControlDetail card_index control`、`SetControl card_index control value`。底层调用 `amixer`；没有 ALSA/进程服务时返回 `not supported` 或后端错误。控制值保持原始 amixer 文本，不要假设只能是整数。

### sudo 专用信号

#### `cp0_signal_sudo_argv_async`

签名：`(std::list<std::string> argv, int auth_timeout_ms, int exec_timeout_ms, std::function<void(int,int)> complete, std::function<void(int,uint64_t)> started)`。`started(ret, request_id)` 先返回提交结果；成功 ret=0 且 request_id 非零。之后 `complete(result_code, exit_code)` 恰好一次。需要取消时调用 `cp0_signal_sudo_cancel(request_id, done)`，`done` 收到 0 表示已接受取消。超时和取消结果仍通过 complete 回调报告。

#### `cp0_signal_system_admin_async`

签名同上，但 args 不是任意 argv，而是受限的系统管理命令：

| args | 实际操作 |
| --- | --- |
| `{"AdbSet","0|1"}` | 切换 ADB |
| `{"AdbAuthorize","公钥"}` | 授权 ADB 公钥，长度 680..2048 且不能含换行 |
| `{"AdbRevoke","指纹"}` | 撤销 64 位十六进制指纹 |
| `{"AdbClearAuthorizations"}` | 清理全部授权 |
| `{"NtpSet","0|1"}` | 设置 NTP |
| `{"TimeSet","YYYY-MM-DD HH:MM:SS"}` | 设置系统时间并写 RTC |

参数校验失败只调用 `started(-EINVAL, 0)`，不会产生 complete 回调。UI 页面应保存 request id，并在离开页面或超时路径调用取消。

### 保留/当前未安装实现的信号

`cp0_signal_network()`、`cp0_signal_forkexec()` 在信号计划中保留，但当前 `cp0_lvgl` 源码没有对应注册点；不要把它们当作可用公共服务。新增实现时必须同时补注册、生命周期清理、SDL/设备行为和测试。

## 5. 修改和排错规则

1. 先看本文件和 `include/signal_register_plan.h`，确认调用签名、命令名、返回编码。
2. 修改接口时同步更新设备端与 SDL 后端、C 包装函数、调用方和测试；新增外部信号必须在 `signal_register_plan.h` 使用 `def_hal_fun` 声明。
3. 修 bug 时必须检查对应实现文件和 contract 文件，不能只根据本文推断行为；重点检查回调线程、服务是否初始化、反初始化是否仍有后台线程、wire 数据是否需要转义。
4. 运行模块测试：`ext_components/cp0_lvgl/tests/run_tests.sh`。涉及平台命令、BlueZ、libcamera、framebuffer 或 sudo 的改动，还要在目标平台做对应集成验证。
