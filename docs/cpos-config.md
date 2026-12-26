# cpos.conf 硬件配置参考

`/usr/share/APPLaunch/etc/cpos.conf` 是 `cp0_lvgl` 设备侧读取的板级硬件配置，用于在不重新编译的情况下覆盖键盘输入、framebuffer、背光 sysfs 设备以及 ExtPort 5V 电源开关的默认值。

- 配置文件是**可选的**：默认不预置安装；文件不存在、不可读或某个键缺失时使用编译默认值（`ext_components/cp0_lvgl/include/cp0_cpos_defaults.h`）。
- 程序**只读**该文件：不会创建、修改、回写或把默认值迁移进去。
- 本文档描述设备侧（cp0）行为；SDL / web / win32 后端的 HAL 保持 stub 行为，不访问真实 sysfs/GPIO。

## 1. 文件位置与生效方式

```text
/usr/share/APPLaunch/etc/cpos.conf
```

- 由 `cp0_lvgl` 直接读取，**与应用设置文件 `/var/lib/applaunch/settings` 相互独立**：前者是板级硬件配置（root 管理），后者是用户设置（Settings 页面读写）。
- 要求是**常规文件**、大小不超过 **64 KiB**、对运行 APPLaunch 的用户可读。非普通文件（如目录、设备节点）、读取失败或超过上限时，整份文件按不存在处理，回退编译默认值。
- **懒加载**：首次访问任一硬件参数时读取一次，之后进程内复用同一份只读快照；运行期间修改文件不会生效。修改后需重启 APPLaunch 服务（或重新启动进程）。
- 不要提交或预置默认的 `cpos.conf`；需要覆盖时由用户/镜像侧显式创建，例如：

```bash
sudo install -D -m 0644 ./cpos.conf /usr/share/APPLaunch/etc/cpos.conf
```

- 仓库随包提供一份**仅含注释**的参考模板 `/usr/share/APPLaunch/etc/cpos.conf.temple`（源码位置 `projects/APPLaunch/APPLaunch/etc/cpos.conf.temple`，后缀 `.temple` 沿用仓库已有模板命名如 `vim.desktop.temple`）。它不会被 `cp0_lvgl` 读取（程序只读 `cpos.conf`），原样复制为 `cpos.conf` 与没有配置文件等价，用于按机型标定/覆盖默认值时的参考。

## 2. 文件格式

扁平的点分键 `key=value`，每行一项：

```ini
# 整行注释以 # 或 ; 开头
; 另一种整行注释
input.keyboard_device = /dev/input/by-path/platform-3f804000.i2c-event
framebuffer.device = /dev/fb0
```

规则：

| 规则 | 行为 |
| --- | --- |
| 注释 | `#` 或 `;` 必须是**首个非空白字符**（整行注释）；**不支持行尾注释**，`value` 后面的 `#` 会被当作值的一部分 |
| 空白 | 键和值两侧的空白会被裁剪；允许 `key = value` |
| 引号/转义 | 不支持；不要给路径加引号，引号会成为值的一部分 |
| 重复键 | 后者覆盖前者（同一份文件内按出现顺序，最后一次生效） |
| 未知键 | 忽略，不影响其他键，不会被写回 |
| 非法行 | 缺少 `=`、键为空等行忽略 |
| 空值 | 对 `input.*`、`framebuffer.device`、`backlight.*`、`power.*.chip/line/active_low` 视为未设置；`power.*.led=` 显式留空表示禁用 LED 路径（见下文） |
| 行尾 | 支持 LF 和 CRLF |
| UTF-8 BOM | 不支持；带 BOM 的首行键会被当作未知键（其余行仍生效） |
| 大小 | 最大 64 KiB；超过按文件不可用处理，回退默认 |

文件不做变量展开、include 或条件语法；值按原样使用（布尔值见 `active_low`）。`cpos.conf` 内的候选值用逗号分隔（文件本身按行解析）；编译默认候选列表在 `cp0_cpos_defaults.h` 中用换行（`\n`）分隔，见 §5。固定硬件默认（GPIO debugfs、BACKLIGHT GPIO、ACT LED、cpufreq governor 路径，见 §5）也定义在 `cp0_cpos_defaults.h`，但**不是** `cpos.conf` 可配键，写入同名 key 会被当作未知键忽略。

## 3. 优先级

```text
环境变量  >  cpos.conf 显式键  >  编译默认值
```

- 环境变量为空字符串时视为未设置。
- 只有下列键支持环境变量覆盖；`backlight.*` 与 `power.*` **没有**环境变量覆盖，只有 cpos.conf 显式键和编译默认值：

| 配置键 | 环境变量（从高到低） |
| --- | --- |
| `input.keyboard_device` | `APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE` |
| `input.keyboard_map` | `LV_LINUX_KEYBOARD_MAP` > `APPLAUNCH_LINUX_KEYBOARD_MAP` |
| `framebuffer.device` | `LV_LINUX_FBDEV_DEVICE` > `APPLAUNCH_LINUX_FBDEV_DEVICE` |
| `backlight.*`、`power.*` | 无 |

- **环境变量始终是第一优先级**：即使 `cpos.conf` 显式设置了同名键，只要对应环境变量非空，环境变量就会生效并短路 `cpos.conf` 与默认值。设备上 systemd 服务通过 `Environment=LV_LINUX_FBDEV_DEVICE=... LV_LINUX_KEYBOARD_DEVICE=...` 注入路径时同样按此规则覆盖 `cpos.conf`；需要让 `cpos.conf` 生效时必须先清空对应环境变量。
- 键盘设备只导出**显式环境变量覆盖**：`commount.c` 把 `APPLAUNCH_LINUX_KEYBOARD_DEVICE`（优先）或 `LV_LINUX_KEYBOARD_DEVICE` 镜像到两者，自动探测到的节点不写回环境变量，而由运行时键盘解析器实时解析；keymap 会导出到 `APPLAUNCH_LINUX_KEYBOARD_MAP`（`LV_LINUX_KEYBOARD_MAP` 已设置时沿用其值）。实际打开的 framebuffer 会由 `init_freambuffer_disp()` 导出到 `APPLAUNCH_LINUX_FBDEV_DEVICE` / `LV_LINUX_FBDEV_DEVICE`，供子进程和截图/RPC 复用最终值。
- `input.keyboard_device` 与 `framebuffer.device` 支持多候选：环境变量值**原样使用**（不拆分、不探测，直接短路）；环境变量未设置时，`cpos.conf` 内的值用逗号分隔，按候选顺序探测（首个存在者生效，都不存在时取第一项）；都未设置时探测编译默认候选。编译默认候选列表用 `\n` 分隔（见 §5）。同一份 `cpos.conf` 可跨机型复用，见 §7。

## 4. 配置项

### 4.1 输入

| 键 | 值 | 默认值 | 说明 |
| --- | --- | --- | --- |
| `input.keyboard_device` | evdev 节点路径，或逗号分隔候选 | 两候选（`\n` 分隔、按顺序探测）：旧板 I2C `/dev/input/by-path/platform-3f804000.i2c-event`、CardputerQ SPI `/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event` | 首个存在的节点生效；均不存在时取第一候选（旧板 I2C） |
| `input.keyboard_map` | keymap 文件路径 | `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map` | TCA8418 键码映射文件；不存在时使用内置映射表 |

`input.keyboard_device` 解析顺序：

1. 环境变量 `APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE`：**原样使用**（不拆分逗号、不探测），优先级最高；
2. `cpos.conf` 显式键：按逗号拆分候选，按顺序探测第一个存在的节点；
3. 默认候选 `CP0_CPOS_DEFAULT_KEYBOARD_DEVICES`（`\n` 分隔）：按顺序探测第一个存在者。

运行时键盘解析器（`ext_components/cp0_lvgl/src/cp0/cp0_keyboard_device.c`）通过 `cp0_cpos_keyboard_device_candidate_count()` / `cp0_cpos_keyboard_device_candidate_at()` 读取上述有序候选（环境变量覆盖仍由解析器自己按 `APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE` 处理）：它会在节点晚出现时每 2 s 重试，并在 libinput 拒绝某个候选时回退到下一个候选；`cp0_cpos_keyboard_device()` 是配置层的静态快照 getter（首个存在候选，均不存在时取第一候选），不参与运行时的重试/拒绝回退；需要具体路径的调用方（外部应用接力、`cp0_file_path("keyboard_device")`）使用 `cp0_keyboard_device_resolve_or_fallback()`。

默认两候选覆盖 CardputerZero（I2C `platform-3f804000.i2c-event`）与 CardputerQ（SPI `platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event`，与 `/dev/input/cardputer-zero-internal` 指向同一 event3）。同一份配置/默认值可跨机型使用。注意：`cpos.conf` 里的 `input.keyboard_device` 用逗号分隔候选；编译默认列表用 `\n` 分隔；不存在 `CP0_CPOS_DEFAULT_KEYBOARD_DEVICE` 等单数别名宏，匹配完全按候选顺序进行。

`input.keyboard_map` 同样遵循环境变量优先：`LV_LINUX_KEYBOARD_MAP` > `APPLAUNCH_LINUX_KEYBOARD_MAP` > `cpos.conf` 的 `input.keyboard_map` > 编译默认 `CP0_CPOS_DEFAULT_KEYBOARD_MAP`（环境变量为空字符串视为未设置）。

### 4.2 Framebuffer

| 键 | 值 | 默认值 | 说明 |
| --- | --- | --- | --- |
| `framebuffer.device` | 显式 fb 设备路径，或逗号分隔候选 | 默认自动探测顺序：`/dev/fb_lcd` → `/proc/fb` 中含 `st7789` 的 `/dev/fb<N>` → `/dev/fb0`；均不存在时取 `/dev/fb_lcd` | 默认候选列表 `CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES` 为 `/dev/fb_lcd`、`/dev/fb0`（`\n` 分隔）；`/proc/fb` 面板扫描位于第一候选之后、其余候选之前 |

解析顺序：

1. 环境变量 `LV_LINUX_FBDEV_DEVICE` > `APPLAUNCH_LINUX_FBDEV_DEVICE`：**原样使用**（不拆分、不探测），优先级最高；
2. `cpos.conf` 显式值（逗号候选）：探测首个存在者；都不存在时取第一项；
3. 默认自动探测（保持原顺序）：先探测第一候选 `/dev/fb_lcd`；不存在时读取 `/proc/fb`，匹配 `CP0_CPOS_DEFAULT_FRAMEBUFFER_PANEL_TOKEN`（`st7789`，可命中 `fb_st7789v` 或 `st7789` 行）并返回对应 `/dev/fb<N>`；未命中时再按顺序探测剩余默认候选 `/dev/fb0`；都不存在时取第一候选 `/dev/fb_lcd`。默认候选列表为 `CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES`（`/dev/fb_lcd` → `/dev/fb0`，`\n` 分隔）。

环境变量和 `cpos.conf` 都未设置时，`/proc/fb` 面板探测由 resolver 内部完成（`parse_proc_fb_panel_device()` / `find_proc_fb_panel_device()`），`cp0_lvgl_freambuffer.c` 直接使用 `cp0_cpos_framebuffer_device()` 的最终结果；`/proc/fb` 文件路径与面板 token 宏同样在 `cp0_cpos_defaults.h` 中定义。`framebuffer.device` 可写多候选，使同一份配置在 `/dev/fb_lcd`、`/dev/fb0` 等不同机型/显示驱动间复用。

该值同时被 LVGL 显示初始化、面板 blank、截图和本地 RPC 截帧使用。

### 4.3 背光

| 键 | 值 | 默认值 | 说明 |
| --- | --- | --- | --- |
| `backlight.devices` | 逗号分隔的 sysfs class 目录候选 | 见下 | **优先于** `backlight.device`；取第一个存在的目录 |
| `backlight.device` | 单个目录或逗号分隔候选 | 见下 | `backlight.devices` 未设置或为空时使用 |

缺省候选顺序（`CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES`，`\n` 分隔）：

1. `/sys/class/backlight/backlight`（旧板/通用节点，在前）
2. `/sys/class/backlight/4a80000.spi:spidev@0:backlight`（CardputerQ SPI 屏背光，在后）

`backlight.devices` / `backlight.device` 在 `cpos.conf` 内用逗号分隔候选；编译默认列表用 `\n` 分隔。解析时按候选顺序对目录执行 `access(dir, F_OK)`，**第一个存在者生效**；顺序与键盘/framebuffer 默认一致（旧板/CardputerQ，通用节点在前），当系统只存在其中一个节点时行为与顺序无关（例如 CardputerQ 实际只有新 SPI 节点，首个存在者即它）。配置候选本身不做存在性过滤，且每次读取亮度路径时重新探测，以兼容驱动加载时序。两个目录都不存在时：`cp0_backlight_read()` 返回 `-1`、`cp0_backlight_max()` 返回 `100`、`cp0_backlight_write()` 返回 `-1`。权限与 udev 说明见 [11-调试与故障排查](launcher工程详细说明/11-调试与故障排查.md) 的 framebuffer/背光小节。

### 4.4 ExtPort 5V 电源开关

| 键 | 值 | 默认值 | 说明 |
| --- | --- | --- | --- |
| `power.ext5v.chip` | `/dev/gpiochipN`、`gpiochipN` 或芯片 name/label | 自动选择，见下 | 例：`/dev/gpiochip1`、`m5io-hub-gpio` |
| `power.ext5v.line` | 数字偏移或 line 名称 | 同上 | 例：`12`、`HAT_EN` |
| `power.ext5v.active_low` | `0`/`1`/`true`/`false`（大小写不敏感） | 同上 | 无效值回退默认 |
| `power.ext5v.led` | LED brightness sysfs 路径 | 旧板/fallback `/sys/class/leds/ext_5v_out/brightness`；CardputerQ `/sys/class/leds/ext_5v_out/brightness` | **留空禁用 LED 路径**，直接走 GPIO |
| `power.grove5v.chip` | 同 `power.ext5v.chip` | 同上 | 同上 |
| `power.grove5v.line` | 同 `power.ext5v.line` | 同上 | 同上 |
| `power.grove5v.active_low` | 同 `power.ext5v.active_low` | 同上 | 同上 |
| `power.grove5v.led` | 同 `power.ext5v.led` | 旧板/fallback `/sys/class/leds/grove_5v_out/brightness`；CardputerQ `/sys/class/leds/grove_5v_out_uart/brightness` | CardputerQ 上 `grove5v` 对应 `grove_5v_out_uart`（UART Grove 供电） |
| `power.grove5v_iic.*` | 同 `power.ext5v.*` | CardputerQ `/sys/class/leds/grove_5v_out_iic/brightness`（line `14`）；旧板默认空 | 仅 CardputerQ 有默认映射；旧板可通过显式配置启用 |
| `power.qwiic.*` | 同 `power.ext5v.*` | CardputerQ `/sys/class/leds/qwiic_out/brightness`（line `12`）；旧板默认空 | 仅 CardputerQ 有默认映射；旧板可通过显式配置启用 |

`chip` 解析：以 `/dev/` 开头的路径直接使用；`gpiochipN` 规格化为 `/dev/gpiochipN`；其他字符串按 GPIO 芯片 `name`/`label` 扫描 `/dev/gpiochip0..31` 匹配（如 `m5io-hub-gpio`），避免芯片编号跨启动变化。
`line` 解析：纯数字按偏移使用；其他字符串通过 GPIO v2 line info 按 line 名称解析（如 `HAT_EN`）。

缺省选择顺序（首次加载配置时探测，优先级从高到低）：

1. `/proc/cardputerzero_hw_id` 存在（旧板，`CP0_CPOS_DEFAULT_HWID_PATH`）→ 使用旧板 `gpiochip1` 映射；
2. 否则 `/sys/bus/platform/drivers/m5io-hub-gpio` 存在（CardputerQ，`CP0_CPOS_DEFAULT_M5IO_HUB_DRIVER_PATH`）→ 使用 `m5io-hub-gpio` 按 label 解析芯片、按 DT 数值偏移与各轨 LED 路径映射四路输出；
3. 否则回退旧 `gpiochip0` 映射（保持历史行为）。

| 条件 | 端口 | chip | line | active_low | LED 默认 |
| --- | --- | --- | --- | --- | --- |
| `/proc/cardputerzero_hw_id` 存在 | `ext5v` | `/dev/gpiochip1` | `12` | `0` | `/sys/class/leds/ext_5v_out/brightness` |
| `/proc/cardputerzero_hw_id` 存在 | `grove5v` | `/dev/gpiochip1` | `3` | `0` | `/sys/class/leds/grove_5v_out/brightness` |
| 无 hw_id，且 `/sys/bus/platform/drivers/m5io-hub-gpio` 存在（CardputerQ） | `ext5v`（`ext_5v_out`） | `m5io-hub-gpio` | `13` | `0` | `/sys/class/leds/ext_5v_out/brightness` |
| 同上 | `grove5v`（`grove_5v_out_uart`） | `m5io-hub-gpio` | `9` | `0` | `/sys/class/leds/grove_5v_out_uart/brightness` |
| 同上 | `grove5v_iic`（`grove_5v_out_iic`） | `m5io-hub-gpio` | `14` | `0` | `/sys/class/leds/grove_5v_out_iic/brightness` |
| 同上 | `qwiic`（`qwiic_out`） | `m5io-hub-gpio` | `12` | `0` | `/sys/class/leds/qwiic_out/brightness` |
| 两者都不存在 | `ext5v` | `/dev/gpiochip0` | `5` | `1` | `/sys/class/leds/ext_5v_out/brightness` |
| 两者都不存在 | `grove5v` | `/dev/gpiochip0` | `17` | `0` | `/sys/class/leds/grove_5v_out/brightness` |

CardputerQ 自动检测避免了无 `cpos.conf` 时误用旧 fallback（PMIC `gpiochip0` line 5）的风险；旧板 `hw_id` 与 m5io 驱动同时存在时，`hw_id` 优先。
`grove5v_iic` 与 `qwiic` 只有 CardputerQ 分支提供默认映射；旧板/fallback 分支两者为空，但可通过 `power.grove5v_iic.*` / `power.qwiic.*` 显式配置。

读写流程：若配置了 LED 路径且节点存在，则优先通过 LED brightness 节点读写；LED 节点不存在（`ENOENT`）时回退到 GPIO。`power.*.led=` 留空可强制跳过 LED 路径。

GPIO 读取以 **as-is** 方式请求（`req.config.flags = 0`，不改变引脚方向），以适配输出-only 的电源开关引脚（如 CardputerQ 的 `m5io-hub-gpio`）；若强制请求 `GPIO_V2_LINE_FLAG_INPUT`，gpiolib 会调用 `direction_input()`，扩展器对输出-only 引脚返回 `EINVAL`，导致 `GpioGet` 失败。

CardputerQ 映射（与 DT 节点 `ext_5v_out` / `grove_5v_out_uart` / `grove_5v_out_iic` / `qwiic_out` 对齐）：

| 端口/别名 | DT 标签 | line offset | LED 默认 |
| --- | --- | --- | --- |
| `EXT5V` / `ext_5v_out` | `ext_5v_out`（HAT/CAP_EXT 5V） | `13` | `/sys/class/leds/ext_5v_out/brightness` |
| `GROVE5V` / `grove_5v_out_uart` | `grove_5v_out_uart`（UART Grove 供电） | `9` | `/sys/class/leds/grove_5v_out_uart/brightness` |
| `GROVE5V_IIC` / `grove_5v_out_iic` | `grove_5v_out_iic`（IIC Grove 供电） | `14` | `/sys/class/leds/grove_5v_out_iic/brightness` |
| `QWIIC_OUT` / `qwiic_out` | `qwiic_out`（Qwiic 供电） | `12` | `/sys/class/leds/qwiic_out/brightness` |

四路均为 `chip=m5io-hub-gpio`、`active_low=0`。LED 节点存在时优先通过 brightness 节点读写；节点不存在（`ENOENT`）时回退到对应 GPIOLINE。注意：关断 `ext_5v_out`（HAT/CAP_EXT 5V）会使 HAT/CAP_EXT 5V 与 HAT_3V3 电平转换域失效（历史联调有 HAT 电源循环后治具失联记录），操作前请确认外设/HAT 状态。

另外，`commount.cpp` 的 `reset_extport_outputs()` 在每次 APPLaunch 启动时都会把四路输出复位为 `0`（发送 `EXT5V` / `GROVE5V` 向后兼容，另加 `GROVE5V_IIC` / `QWIIC_OUT` 覆盖 CardputerQ 后两路；旧板上后两个为空操作）。CardputerQ 上这会驱动全部四路为低；如不希望启动时关闭某一路，请在硬件/镜像侧或产品策略上确认，必要时调整映射或复位行为。

> ExtPort 5V 配置覆盖 `EXT5V` / `GROVE5V` / `GROVE5V_IIC` / `QWIIC_OUT` 四路（其中后两路默认仅在 CardputerQ 生效）；`BACKLIGHT` GPIO（`m5ioe1` line 9）、ACT LED、cpufreq 等固定硬件默认集中在 `cp0_cpos_defaults.h`（见 §5），但不是 cpos.conf 可配键；电池等也不在 cpos.conf 范围内。

## 5. 编译默认值

默认值集中在 `ext_components/cp0_lvgl/include/cp0_cpos_defaults.h`（宏前缀 `CP0_CPOS_`），与本文档保持同步：

```c
#define CP0_CPOS_CONFIG_PATH "/usr/share/APPLaunch/etc/cpos.conf"
#define CP0_CPOS_DEFAULT_KEYBOARD_DEVICES \
    "/dev/input/by-path/platform-3f804000.i2c-event\n" \
    "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event"
#define CP0_CPOS_DEFAULT_KEYBOARD_MAP "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map"
#define CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES \
    "/dev/fb_lcd\n" \
    "/dev/fb0"
#define CP0_CPOS_DEFAULT_FRAMEBUFFER_PROC_FB "/proc/fb"
#define CP0_CPOS_DEFAULT_FRAMEBUFFER_PANEL_TOKEN "st7789"
#define CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES \
    "/sys/class/backlight/backlight\n" \
    "/sys/class/backlight/4a80000.spi:spidev@0:backlight"
/* Fixed hardware defaults that are compiled-in only (not cpos.conf keys):
 * GPIO debugfs path, BACKLIGHT GPIO controller/line, ACT LED directory and
 * cpufreq governor paths. */
#define CP0_CPOS_DEFAULT_GPIO_DEBUG_PATH "/sys/kernel/debug/gpio"
#define CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_CONTROLLER "m5ioe1"
#define CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_LINE 9
#define CP0_CPOS_DEFAULT_STATUS_LED_DIR "/sys/class/leds/ACT"
#define CP0_CPOS_DEFAULT_CPUFREQ_GOVERNOR_PATHS \
    "/sys/devices/system/cpu/cpufreq/policy0/scaling_governor\n" \
    "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"
#define CP0_CPOS_DEFAULT_HWID_PATH "/proc/cardputerzero_hw_id"
#define CP0_CPOS_DEFAULT_EXT5V_LED "/sys/class/leds/ext_5v_out/brightness"
#define CP0_CPOS_DEFAULT_GROVE5V_LED "/sys/class/leds/grove_5v_out/brightness"
/* CardputerQ (UNO Q) ExtPort defaults: selected when hw_id is absent and the
 * m5io-hub-gpio expander driver is present.  Four rails use numeric DT line
 * offsets and their LED brightness nodes (GPIO fallback when absent). */
#define CP0_CPOS_DEFAULT_M5IO_HUB_DRIVER_PATH "/sys/bus/platform/drivers/m5io-hub-gpio"
#define CP0_CPOS_DEFAULT_M5IO_HUB_CHIP "m5io-hub-gpio"
#define CP0_CPOS_DEFAULT_M5IO_EXT5V_LINE "13"
#define CP0_CPOS_DEFAULT_M5IO_EXT5V_ACTIVE_LOW 0
#define CP0_CPOS_DEFAULT_M5IO_EXT5V_LED "/sys/class/leds/ext_5v_out/brightness"
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_LINE "9"
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_ACTIVE_LOW 0
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_LED "/sys/class/leds/grove_5v_out_uart/brightness"
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LINE "14"
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_ACTIVE_LOW 0
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LED "/sys/class/leds/grove_5v_out_iic/brightness"
#define CP0_CPOS_DEFAULT_M5IO_QWIIC_LINE "12"
#define CP0_CPOS_DEFAULT_M5IO_QWIIC_ACTIVE_LOW 0
#define CP0_CPOS_DEFAULT_M5IO_QWIIC_LED "/sys/class/leds/qwiic_out/brightness"
```

编译默认候选列表用 `\n` 分隔；`cpos.conf` 内的候选值仍用逗号分隔。旧的单数/别名宏（`CP0_CPOS_DEFAULT_KEYBOARD_DEVICE`、`CP0_CPOS_DEFAULT_FRAMEBUFFER_LCD`、`CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICE`）已删除；framebuffer 保留 `/proc/fb` 面板扫描（`CP0_CPOS_DEFAULT_FRAMEBUFFER_PROC_FB` / `CP0_CPOS_DEFAULT_FRAMEBUFFER_PANEL_TOKEN`），默认自动探测顺序为 `/dev/fb_lcd` → `/proc/fb` 面板条目 → `/dev/fb0`，均不存在时取第一候选 `/dev/fb_lcd`。ExtPort 的 hw_id/回退芯片、line 与 `active_low` 默认值（以及 CardputerQ 的 m5io 默认值）也定义在该头文件中。

固定硬件默认（`CP0_CPOS_DEFAULT_GPIO_DEBUG_PATH`、`CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_CONTROLLER` / `CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_LINE`、`CP0_CPOS_DEFAULT_STATUS_LED_DIR`、`CP0_CPOS_DEFAULT_CPUFREQ_GOVERNOR_PATHS`）同样集中在 `cp0_cpos_defaults.h`，由 `cp0_lvgl_settings.cpp` 直接引用，但**仅作为编译期兜底，不提供 cpos.conf key**；`cpos.conf` 的可配范围仍只有输入、framebuffer、背光与 ExtPort 5V（`power.*`）。其中 cpufreq governor 候选列表为换行分隔，`settings.cpp` 用 `split_lines` 解析。

## 6. 示例

### 6.1 旧板（CardputerZero，`3f804000` I2C 键盘）

```ini
# 旧板示例：显式写出当前默认值，便于按需修改
# 键盘默认候选已同时包含旧板 I2C 与 CardputerQ SPI（编译默认列表换行分隔，
# 首个存在者生效）；cpos.conf 里可写逗号候选。单机型/显式写法（旧板）：
input.keyboard_device=/dev/input/by-path/platform-3f804000.i2c-event
input.keyboard_map=/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map

# framebuffer 缺省自动探测：/dev/fb_lcd -> /proc/fb 中 st7789 条目 -> /dev/fb0
# （均不存在时取 /dev/fb_lcd）
# framebuffer.device=/dev/fb0

# 背光候选：旧节点在前、新 SPI 节点在后（首个存在者生效）
backlight.devices=/sys/class/backlight/backlight,/sys/class/backlight/4a80000.spi:spidev@0:backlight

# ExtPort 5V：缺省按 /proc/cardputerzero_hw_id 自动选择；
# 下面是 hw_id 存在时的显式写法（与默认等价）
power.ext5v.chip=/dev/gpiochip1
power.ext5v.line=12
power.ext5v.active_low=0
power.ext5v.led=/sys/class/leds/ext_5v_out/brightness
power.grove5v.chip=/dev/gpiochip1
power.grove5v.line=3
power.grove5v.active_low=0
power.grove5v.led=/sys/class/leds/grove_5v_out/brightness
```

### 6.2 CardputerQ（已调研推荐值）

> 以下为根据 CardputerQ 实测与硬件调研整理的推荐示例；`power.*` 与 DT 节点 `ext_5v_out` / `grove_5v_out_uart` / `grove_5v_out_iic` / `qwiic_out` 对齐。可直接作为 `/usr/share/APPLaunch/etc/cpos.conf` 的基础。

即使不写 `cpos.conf`，当系统存在 `/sys/bus/platform/drivers/m5io-hub-gpio` 时，ExtPort 5V 默认值也会自动选用下面的 `power.*` 映射；键盘默认候选已覆盖旧板 I2C 与 CardputerQ SPI（按存在性自动选择），framebuffer 按默认有序候选 `/dev/fb_lcd` → `/dev/fb0` 探测（均不存在取 `/dev/fb_lcd`），背光按默认候选顺序探测。示例用于显式声明或按需覆盖。

```ini
# CardputerQ 推荐示例
# 内置键盘：CardputerQ 使用 SPI keypad；/dev/input/cardputer-zero-internal 与
# SPI by-path 指向同一个 event3，两者等价。默认候选（换行分隔）已包含旧板
# I2C + CardputerQ SPI 并按存在性自动选择，通常无需配置；如需显式指定推荐稳定软链：
input.keyboard_device=/dev/input/cardputer-zero-internal
# 等价写法（SPI by-path，service 当前使用）：
# input.keyboard_device=/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event
input.keyboard_map=/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map

# CardputerQ 当前 framebuffer 为 /dev/fb0（默认候选第二项；/dev/fb_lcd 不存在时自动选中）
framebuffer.device=/dev/fb0

# 实测只有新的 SPI 背光节点；默认候选顺序为旧 backlight → 新 SPI，
# CardputerQ 上首个存在者即新 SPI，此处按默认顺序显式写出
backlight.devices=/sys/class/backlight/backlight,/sys/class/backlight/4a80000.spi:spidev@0:backlight

# ExtPort 5V：四路输出；芯片按 label 解析（芯片号跨启动会变化），
# line 使用 DT gpios 偏移（也可按 line 名覆盖），LED 节点不存在时回退 GPIO
# ext_5v_out：offset 13（HAT/CAP_EXT 5V）
power.ext5v.chip=m5io-hub-gpio
power.ext5v.line=13
power.ext5v.active_low=0
power.ext5v.led=/sys/class/leds/ext_5v_out/brightness

# grove_5v_out_uart：offset 9（UART Grove 供电）
power.grove5v.chip=m5io-hub-gpio
power.grove5v.line=9
power.grove5v.active_low=0
power.grove5v.led=/sys/class/leds/grove_5v_out_uart/brightness

# grove_5v_out_iic：offset 14（IIC Grove 供电）
power.grove5v_iic.chip=m5io-hub-gpio
power.grove5v_iic.line=14
power.grove5v_iic.active_low=0
power.grove5v_iic.led=/sys/class/leds/grove_5v_out_iic/brightness

# qwiic_out：offset 12（Qwiic 供电）
power.qwiic.chip=m5io-hub-gpio
power.qwiic.line=12
power.qwiic.active_low=0
power.qwiic.led=/sys/class/leds/qwiic_out/brightness
```

说明：

- `power.ext5v.*`：`chip=m5io-hub-gpio`、`line=13`（`ext_5v_out`）、`active_low=0`、`led=/sys/class/leds/ext_5v_out/brightness`。
- `power.grove5v.*`：`chip=m5io-hub-gpio`、`line=9`（`grove_5v_out_uart`，UART Grove）、`active_low=0`、`led=/sys/class/leds/grove_5v_out_uart/brightness`。
- `power.grove5v_iic.*`：`chip=m5io-hub-gpio`、`line=14`（`grove_5v_out_iic`，IIC Grove）、`active_low=0`、`led=/sys/class/leds/grove_5v_out_iic/brightness`。
- `power.qwiic.*`：`chip=m5io-hub-gpio`、`line=12`（`qwiic_out`）、`active_low=0`、`led=/sys/class/leds/qwiic_out/brightness`。
- LED 策略：若 LED brightness 节点存在则优先使用；节点不存在（`ENOENT`）时自动回退到对应 GPIOLINE。需要强制走 GPIO 时可显式设置 `power.*.led=`。
- 设置页的 ExtPort 菜单在 CardputerQ 上显示四个开关（Ext 5V / Grove 5V UART / Grove 5V IIC / Qwiic Out），旧板保持 Ext 5V / Grove 5V 两路。
- 输入：默认键盘候选已自动覆盖旧板 I2C 与 CardputerQ SPI；`/dev/input/cardputer-zero-internal` 与 SPI by-path 指向同一 event3，可互换；推荐稳定软链或保留 service 当前 by-path。
- **注意**：关断 `ext_5v_out`（HAT/CAP_EXT 5V）会使 HAT/CAP_EXT 5V 与 HAT_3V3 电平转换域失效（历史联调出现过 HAT 电源循环后治具失联）；操作前请确认外设/HAT 状态。

## 7. 多机型与多配置文件兼容

- **当前仅读取固定单一路径** `/usr/share/APPLaunch/etc/cpos.conf`：不做 `/etc/...` 覆盖、`cpos.d/*.conf` 分层或多文件合并；多机型兼容通过默认候选、自动检测与逗号候选实现，使同一份 `cpos.conf` 可在 CardputerZero、CardputerQ 等机型间复用。若未来需要真正的多文件分层/合并，需另行约定路径顺序与合并语义。
- **默认候选覆盖主流机型**：键盘默认候选包含旧板 I2C（`platform-3f804000.i2c-event`）与 CardputerQ SPI（`platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event`），按节点是否存在自动选择；framebuffer 默认自动探测顺序为 `/dev/fb_lcd` → `/proc/fb` 中含 `st7789` 的 `/dev/fb<N>` → `/dev/fb0`（均不存在取 `/dev/fb_lcd`）；背光默认候选为旧 `backlight` 节点在前、新 SPI 节点在后；ExtPort 5V 通过 `/proc/cardputerzero_hw_id` 与 `/sys/bus/platform/drivers/m5io-hub-gpio` 自动识别旧板/CardputerQ，均不存在时才回退旧 `gpiochip0` 映射。
- **默认列表分隔符**：编译默认候选列表（`CP0_CPOS_DEFAULT_KEYBOARD_DEVICES`、`CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES`、`CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES`）用 `\n` 分隔（设备路径本身可能包含逗号）；`cpos.conf` 内的候选值仍用逗号分隔（文件按行解析）。因此单个路径若本身包含逗号，无法写进 `cpos.conf` 的逗号候选，只能用环境变量原样值或编译默认候选表达。单数/别名宏已删除，均按候选顺序匹配。
- **逐键回退**：环境变量始终优先；环境变量未设置时，`cpos.conf` 缺少某个键只对该键回退到编译默认值，其余显式键仍生效；整份文件缺失、不可读或超过 64 KiB 时全部按键回退到环境变量/编译默认值；未知键与非法行被忽略，不影响其他键。

**同一文件跨机型**：`input.keyboard_device`、`framebuffer.device`、`backlight.device`/`backlight.devices` 都支持逗号分隔候选，按顺序探测首个存在者；键盘/framebuffer 候选都不存在时取第一项，背光候选都不存在时视为无可用背光设备（`cp0_backlight_read` 返回 -1、`cp0_backlight_max` 返回 100、`cp0_backlight_write` 返回 -1，与旧行为一致）。因此可以把多机型的节点路径写在同一行，同一份 `cpos.conf` 可在 CardputerZero、CardputerQ 等不同机型/显示驱动间复用，不需要为每个机型维护多份文件。例如：

```ini
input.keyboard_device=/dev/input/by-path/platform-3f804000.i2c-event,/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event
framebuffer.device=/dev/fb_lcd,/dev/fb0
backlight.devices=/sys/class/backlight/backlight,/sys/class/backlight/4a80000.spi:spidev@0:backlight
```

- **环境变量优先**：环境变量值原样使用、不做逗号拆分与存在性探测，且始终高于 `cpos.conf` 显式键；如需使用 `cpos.conf` 的多候选值，请先取消对应环境变量（如 systemd 服务里的 `Environment=LV_LINUX_KEYBOARD_DEVICE=...` / `LV_LINUX_FBDEV_DEVICE=...`）。
- **不预置**：默认安装不提供 `cpos.conf`（只随包提供不生效的 `cpos.conf.temple` 参考模板）；未配置时上述自动候选/检测已能跨机型启动，只有需要覆盖默认值时才显式创建文件。

## 8. 懒加载与快照语义

- 实现在 `ext_components/cp0_lvgl/src/cp0_cpos_config.cpp`：第一次调用任一 `cp0_cpos_*` getter 时，在 `effective_config()` 内用函数内 `static const` 完成一次解析（C++11 线程安全首次初始化），读取 `cpos.conf`、环境变量、`/proc/cardputerzero_hw_id` 与 `/sys/bus/platform/drivers/m5io-hub-gpio` 的存在性；`cpos.conf` 候选值用 `split_list`（逗号）拆分，编译默认候选列表用 `split_lines`（换行）拆分，并按候选顺序做存在性探测（默认 `access(path, F_OK) == 0`），合并为不可变快照；之后的调用直接复用。
- `input.keyboard_device` 与 `framebuffer.device` 的合并顺序为环境变量 > `cpos.conf` 显式键 > 编译默认候选；没有 env/conf 覆盖时按默认候选顺序探测（首个存在者；均不存在取第一候选；framebuffer 在 `/dev/fb_lcd` 不存在时插入 `/proc/fb` 面板扫描）；`cp0_cpos_framebuffer_device()` 因此不会再返回空字符串去触发外部自动探测。
- 只有首次访问才读文件；未访问任何硬件参数时不会读取配置。
- 进程运行期间**不会**监听、重读或重新解析 `cpos.conf`；修改配置请重启 APPLaunch。
- getter 返回的字符串指针指向进程级静态快照，生命周期到进程结束；需要长期保存时请自行复制。
- `cp0_cpos_backlight_device_count()`/`cp0_cpos_backlight_device_at(index)` 返回配置候选列表（未做存在性过滤）；`index` 越界时 `at()` 返回空字符串。

## 9. 不写出说明

- `cp0_lvgl` 生产代码只以只读方式打开 `cpos.conf`（`O_RDONLY`），不会写入、创建、截断或删除它。
- 文件不存在时直接使用编译默认值，**不会生成**默认 `cpos.conf`。
- 仓库与默认安装包不预置 `cpos.conf`（只随包提供不生效的 `cpos.conf.temple` 参考模板）；设备镜像若创建了空的 `cpos.conf`，其效果与文件不存在相同（全部使用默认值）。
- 未知键、重复键和注释不会被整理或回写；不要依赖程序帮你“清洗”配置。
- 默认安装包不包含 `/usr/share/APPLaunch/etc/cpos.conf`；需要覆盖时由用户/镜像显式提供。同目录的 `cpos.conf.temple` 只是参考模板，不生效。

## 10. 源码与 C ABI 位置

| 文件 | 内容 |
| --- | --- |
| `ext_components/cp0_lvgl/include/cp0_cpos_defaults.h` | 配置路径、编译默认值、固定硬件默认值与默认 LED/GPIO 映射 |
| `ext_components/cp0_lvgl/src/cp0_cpos_config.h` | 供 C 源使用的 C ABI 声明（**只在此处声明**，不在 `cp0_lvgl_app.h`） |
| `ext_components/cp0_lvgl/src/cp0_cpos_config.hpp` | C++ 纯函数解析/合并接口（供单测；`ResolveInputs` 可注入 `exists` 探针） |
| `ext_components/cp0_lvgl/src/cp0_cpos_config.cpp` | 解析、优先级合并、懒加载快照和 getter 实现 |

C ABI：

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

- `cp0_cpos_extport_gpio` 的 `name` 为 `EXT5V` / `GROVE5V` / `GROVE5V_IIC` / `QWIIC_OUT`（大小写不敏感，兼容 `extport_5vout` / `extport_usb` 旧别名与 `ext_5v_out` / `grove_5v_out_uart` / `grove_5v_out_iic` / `qwiic_out` DT 标签）；命中返回 1 并填充 `out`，未知端口返回 0。
- `cp0_cpos_keyboard_device()` / `cp0_cpos_framebuffer_device()` 返回解析后的单个最终路径（不含换行/逗号）；环境变量和 `cpos.conf` 都未设置时，framebuffer 返回默认自动探测结果（`/dev/fb_lcd` → `/proc/fb` 面板条目 → `/dev/fb0`，均不存在取 `/dev/fb_lcd`），不再用空字符串表示走外部自动探测。
- 内部接线：`cp0_keyboard_device.c`（键盘候选列表来自 `cp0_cpos_keyboard_device_candidate_*`，并负责环境变量优先、晚探测重试与拒绝回退；`commount.c` 仅导出显式环境变量覆盖，自动探测的键盘路径由 `cp0_lvgl_keyboard.c`、`cp0_lvgl_filesystem.cpp`、`cp0_external_app_runner.cpp` 通过运行时解析器实时获取）、`cp0_keyboard_keymap.c`（`cp0_cpos_keyboard_map()`）、`cp0_cpos_config.cpp`（framebuffer 候选与 `/proc/fb` 面板探测）、`cp0_lvgl_freambuffer.c`（直接使用 `cp0_cpos_framebuffer_device()` 的最终路径）、`cp0_lvgl_settings.cpp`（面板 blank：env → getter → `split_lines(CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES)`；ExtPort 5V；固定硬件默认 GPIO debugfs/BACKLIGHT GPIO/ACT LED/cpufreq 通过 `CP0_CPOS_DEFAULT_*` 宏引用）、`cp0_lvgl_screenshot.cpp`、`cp0_lvgl_rpc.cpp`（env → getter，不再引用 framebuffer 默认宏）、`cp0_backlight_sysfs.hpp`（配置候选）、`cp0_settings_policy.cpp`（用 `split_lines` 解析背光默认候选）。
- 固定硬件默认：GPIO debugfs 路径、`BACKLIGHT` GPIO（`m5ioe1` line 9）、ACT LED 目录与 cpufreq governor 路径集中在 `cp0_cpos_defaults.h`（`CP0_CPOS_DEFAULT_GPIO_DEBUG_PATH` / `_BACKLIGHT_GPIO_CONTROLLER` / `_BACKLIGHT_GPIO_LINE` / `_STATUS_LED_DIR` / `_CPUFREQ_GOVERNOR_PATHS`），仅作编译期兜底，**不提供 cpos.conf key**（cpos.conf 可配范围仅输入、framebuffer、背光与 ExtPort 5V）；电池等同样不在 cpos.conf 范围内。

## 11. 排障

1. **确认文件本身有效**

```bash
ls -l /usr/share/APPLaunch/etc/cpos.conf
file /usr/share/APPLaunch/etc/cpos.conf
wc -c /usr/share/APPLaunch/etc/cpos.conf
```

必须是常规文件、≤ 64 KiB、对运行用户可读；超过大小或非普通文件会静默回退默认值。

2. **检查格式**

- 注释是否独占一行（`#`/`;` 前不能有内容）；不要在值后写行尾注释。
- 不要给路径加引号；检查键名拼写（全小写点分，如 `backlight.devices`、`power.ext5v.line`）。
- `cpos.conf` 的候选值用逗号分隔；编译默认候选列表的 `\n` 分隔只存在于 `cp0_cpos_defaults.h`，不需要写进配置文件。
- 同一键写了多次时以最后一次为准。

3. **修改后没生效**

- 配置只在进程首次访问硬件参数时加载一次；改完需重启 APPLaunch 服务（或重启设备）。
- 确认改的是 `/usr/share/APPLaunch/etc/cpos.conf`，不是 `/var/lib/applaunch/settings`。

4. **背光仍找不到**

- 先按 [11-调试与故障排查](launcher工程详细说明/11-调试与故障排查.md) 检查 `/sys/class/backlight/` 下实际存在哪些目录。
- 默认候选顺序为旧板 `/sys/class/backlight/backlight` 在前、CardputerQ 新 SPI `/sys/class/backlight/4a80000.spi:spidev@0:backlight` 在后；首个存在者生效，只有其中一个节点存在时行为与顺序无关（CardputerQ 实测仅有新 SPI 节点）。
- 在 `cpos.conf` 中用 `backlight.devices` 显式列出实际节点（按优先级从左到右）。
- 注意节点权限/udev 授权；服务内写入失败未必是配置问题。

5. **键盘无输入**

- 默认键盘候选已包含旧板 I2C 与 CardputerQ SPI，按节点存在性自动选择；CardputerQ 上 `/dev/input/cardputer-zero-internal` 与 SPI by-path 指向同一 event3，可任选其一。
- 用 `ls -l /dev/input/by-path/ /dev/input/event*` 确认节点存在；可在 `input.keyboard_device` 写逗号候选让同一配置跨机型复用（首个存在者生效；默认候选均不存在时取第一候选 `/dev/input/by-path/platform-3f804000.i2c-event`，不再有单数别名宏）。
- 若服务环境变量已设置 `LV_LINUX_KEYBOARD_DEVICE`，它会原样生效（不探测）并**覆盖** `cpos.conf` 的 `input.keyboard_device`；要用 `cpos.conf` 生效，需先取消该环境变量。
- 键码不对时检查 `input.keyboard_map` 指向的 keymap 文件是否存在。

6. **Framebuffer / 截图异常**

- 确认 `/proc/fb` 与 `/dev/fb*`；默认自动探测顺序为 `/dev/fb_lcd` → `/proc/fb` 中含 `st7789` 的 `/dev/fb<N>` → `/dev/fb0`（均不存在取 `/dev/fb_lcd`）。可用 `framebuffer.device` 指定实际节点，也可写逗号候选（按存在性取首个，跨机型复用）；显式配置/环境变量会直接短路 `/proc/fb` 探测。
- 该值同时影响显示初始化、面板 blank、截图和 RPC 截帧。

7. **ExtPort 5V 不工作**

- 确认 `power.ext5v.*`/`power.grove5v.*`/`power.grove5v_iic.*`/`power.qwiic.*` 的 `chip`/`line` 能在设备上解析：`chip` 可用 `/dev/gpiochipN` 或芯片 label；`line` 可用偏移或线名。
- 检查 LED 路径是否存在：若节点不存在会回退 GPIO；若想强制走 GPIO，可设置 `power.*.led=`（留空）。
- 电源开关常为输出-only 引脚：读取状态以 as-is 方式（`flags=0`，不改变方向）请求，而非强制输入方向。若 `GpioGet` 失败或设置页 ExtPort 开关读不到值（例如返回 `EINVAL`），确认使用的是 as-is 读取版本，并检查 chip/line 解析。
- CardputerQ 推荐配置：`chip=m5io-hub-gpio`、`ext5v.line=13`、`grove5v.line=9`、`grove5v_iic.line=14`、`qwiic.line=12`（均为 `active_low=0`），LED 节点路径见 §6.2；节点不存在时自动回退 GPIO。
- 注意 `BACKLIGHT` GPIO、ACT LED 与 cpufreq governor 路径虽然集中在 `cp0_cpos_defaults.h`（见 §5），但不是 cpos.conf 可配键（仅 ExtPort 5V 的 `power.*` 可配），不要把它们写进配置期望生效；电池等同样不在配置范围内。

## 12. 相关文档

- [cp0_lvgl 接口说明](cp0_lvgl.md)（C ABI、`cp0_backlight_*`、硬件接线）
- [11-调试与故障排查](launcher工程详细说明/11-调试与故障排查.md)（framebuffer/背光/输入排查）
- 英文/日文排障：[EN](launcher-project-guide/11-debugging-and-troubleshooting.md)、[JA](launcher-project-guide-ja/11-debugging-and-troubleshooting.md)
