# THERMO NANO

**Thermo Nano** 是运行在 **M5Stack Cardputer Zero** 上的独立 MLX90640 红外热成像仪 APPLaunch 应用。它直接读取 I2C 上的 MLX90640（32×24 像素），使用 Melexis 出厂校准公式计算温度，并通过**帧间差值自适应滤波 + 空间差值中值/锐化 + 双三次插值**提升低分辨率热像的观感和稳定性。

> Thermo Nano — a frame-difference enhanced MLX90640 thermal camera for the M5Stack Cardputer Zero (320×170 framebuffer).

## 功能特性

- 直接通过 `/dev/i2c-1`（地址 `0x33`）读取 MLX90640，启动时自动打开 `ext_5v_out`。
- 使用 Melexis 校准参数和 `MLX90640_CalculateTo` 计算每个像素的真实温度（°C），并处理坏点/异常点。
- **差值增强算法（`D` 键切换）**：
  - **`DIFF+`（默认）**：帧间差值自适应时域滤波 + 5 点十字中值 + **双边滤波（Bilateral）** + **Sobel 边沿强化** + 显示分辨率反锐化
    - 静止像素：低权重融合（0.22），显著压低随机噪声和斑点
    - 帧间差值超过 0.28~0.90°C 的运动/热源像素：立即更新，避免拖影
    - 5 点十字中值：抑制孤立坏点，同时比 3×3 中值保留更多 1 像素热点
    - **双边滤波**：按温度差加权，平坦区域平滑、手部轮廓和指缝边缘保持清晰
    - **边沿强化**：用 Sobel 梯度判断边缘强弱，对强边缘施加 Laplacian / Unsharp 差值增益，平坦区域只给低增益，增强量限幅 ±1.8°C
    - **高分辨率反锐化**：Catmull-Rom 双三次插值后再做一次 3×3 反锐化，让手指轮廓平滑而不发糊
  - **`DIFF`**：时域差值滤波 + 5 点十字中值（不做边缘锐化）
  - **`EDGE`**：不做时域滤波，仅 5 点十字中值 + 双边滤波 + Sobel 边沿强化，适合快速移动场景对比
  - **`RAW`**：不滤波，方便对比原始效果
  - **`FUSION`（双光融合，仅全屏）**：调用 Cardputer Zero 板载 IMX219 摄像头（libcamera），把可见光画面的亮度纹理和边缘细节叠加到热成像配色上，同时保留中心/最高温标注；热像提供温度色彩，可见光补充清晰轮廓和物体纹理。按 `M` 直接进入全屏融合视图（不再需要按 `D` 切换）；应用启动时后台预热摄像头，切入融合无需等待；摄像头请求 320×240 RGB565 小流并通过 `sensorConfig` 强制 IMX219 1640×1232（2×2 binning）完整视场，接受 libcamera 的启动帧（`FrameStartup`），首帧约 0.2~0.3 秒即可显示，热像按实测对齐参数做中心裁切和光学中心补偿（约 0.79×0.74，偏移 -0.87/+0.60 源像素）。融合全屏下可用 `J`/`L` 左右微调、`I`/`K` 上下微调可见光叠加位置，`U`/`O` 缩小/放大可见光叠加比例，参数自动保存到配置文件；无摄像头/失败时自动重试并显示 `CAM OFF`
- **Catmull-Rom 双三次插值**：把 32×24 放大到 176×132（普通模式）或 224×168（全屏模式），画面平滑自然。
- **字体**：优先使用原生 Camera App 同款系统字体 `Noto Sans CJK Medium`，缺失时回退到随应用打包的 IBM Plex Mono；全屏右侧色标为扁平化宽色条（无边框），带 5 个动态温度刻度和 1/8 分度刻度线。
- **8 套热成像配色**（`N` 键）：
  - 原有 4 套保持不变：**铁红 `IRON`**、**白热 `WHITE`**、**彩虹 `RAINBOW`**、熔岩 `INFERNO`
  - 按参考图新增 4 套：**铁水色 `HOTIRON`**（灰度底 + 紫/橙/黄热区）、**彩虹 1 `RAINBOW1`**（经典彩虹 + 粉白高温端）、**彩虹 2 `RAINBOW2`**（紫蓝青绿黄红平滑彩虹，无白热端）、**北极 `ARCTIC`**（蓝青冷色 + 灰过渡 + 金黄/橙暖色）
  - 当前配色会自动保存到 `~/.config/thermonano/config`，下次启动时自动恢复上次选择
- **左右镜像修正**：默认水平翻转以匹配实际方向；按 `X` 可切换镜像（适配不同安装方向）。
- **动态中心/最高温标注**：实时标定热像中心的中间温度和画面最高温度位置，在热像上画出最高温标记环、中心/最高温透明底文字标签（带深色描边，不使用实心背景），标签自动避让不重叠；不再显示最低温和平均温度。
- **自动/保持温标**（`A` 键）：取画面 2%~98% 分位，最小跨度 6°C，平滑跟随，避免温标跳动。
- **冻结画面**（`F` 键）便于观察静止热源。
- **截图**（`P` 或 `Fn+P`）：保存当前屏幕为 PNG，文件位于 `~/thermonano_screenshot_YYYYMMDD_HHMMSS.png`，屏幕会短暂显示 `SCREENSHOT SAVED`。
- **视图切换**（`M` 键）：普通视图 → **全屏融合** → 全屏热像 → 普通视图循环；融合视图固定为全屏。
- 标注中心十字（带中心温度透明标签）和最高温（琥珀圈 + 透明温度标签），右侧遥测显示：
  - 中心温度、最高温度
  - 当前显示模式、配色、自动/保持温标
  - 传感器环境温度 `TA`、供电电压 `VDD`、刷新率 `FPS`、帧间差值 `dT`
- 顶栏显示传感器状态、I2C 地址、帧率、电池和时钟；底栏显示快捷键。
- 传感器缺失时显示诊断页面，每秒自动重试。

## 按键

| 按键 | 功能 |
|---|---|
| `H` | 显示 / 关闭帮助 |
| `D` | 切换滤波模式：`DIFF+` / `DIFF` / `EDGE` / `RAW`（不再包含融合） |
| `N` | 切换热成像配色：`IRON` 铁红 / `WHITE` 白热 / `RAINBOW` 彩虹 / `INFERNO` 熔岩 / `HOTIRON` 铁水色 / `RAINBOW1` 彩虹 1 / `RAINBOW2` 彩虹 2 / `ARCTIC` 北极（`C` 也可作为别名） |
| `X` | 切换水平镜像（左右翻转） |
| `A` | 切换自动温标 / 保持当前温标 |
| `F` | 冻结 / 恢复画面 |
| `M` | 循环视图：普通 → 全屏融合 → 全屏热像 → 普通 |
| `P` / `Fn+P` | 保存当前画面截图到 `~/thermonano_screenshot_YYYYMMDD_HHMMSS.png` |
| `J` / `L`、`I` / `K`（仅全屏融合） | 左/右、上/下微调可见光与热像的对齐位置（步进 2 px，自动保存） |
| `U` / `O`（仅全屏融合） | 缩小 / 放大可见光叠加比例（60%~160%，自动保存） |
| `Esc` 短按 | 帮助 / 返回 |
| `Esc` 长按 0.7 秒 | 退出到 APPLaunch |

## 硬件要求

- M5Stack Cardputer Zero（320×170 RGB565 framebuffer）
- MLX90640 模块（默认 I2C 地址 `0x33`），接扩展口 I2C：
  - `i2c-1`：GPIO2 = SDA1，GPIO3 = SCL1
  - 供电来自 EXT 5V（应用会自动把 `ext_5v_out` 设为 255）
  - 不需要修改 `grove_fun` / `grove_5v_out`
- 模块可参考 MLX90640 官方要求：3.3~5V、I2C 地址 `0x33`、启动后约 150ms 等电源稳定。
- 双光融合需要 Cardputer Zero 板载 IMX219 摄像头和 `libcamera0.8` 运行库（预装 Camera App 使用的同一套 CSI 摄像头通路）；没有摄像头时其他热成像模式不受影响。
- 建议把 I2C1 时钟设为 400kHz（见下方“提升帧率”），MLX90640 内部刷新率设为 16Hz；此时每帧读取约 40ms，界面约 **15~16 FPS**。
- 如果 I2C 仍是默认 100kHz，也可以运行，但完整一帧约 156ms，界面约 5~6 FPS。

## 为什么开源项目的五指轮廓更清晰

MLX90640 只有 **32×24** 像素，手指轮廓是否清晰主要取决于：

1. **视场角与距离**：55° FOV 的 MLX90640（BAA）比 110°（BAB）在每个手指上分配更多像素；手张开放在镜头前 20~40cm，让手掌/手指占据画面中央足够多像素，背景保持较冷（约 18~24°C），手约 32~36°C，温差越大边缘越锐利。
2. **高质量插值**：用 Catmull-Rom 双三次（或 Lanczos）放大，而不是最近邻/双线性，轮廓更平滑。
3. **保边降噪**：双边滤波、时域差值滤波、十字中值，先压掉 32×24 的热噪声和棋盘格噪声，再做锐化，避免把噪点当成边缘。
4. **边沿强化**：Sobel 梯度引导的 Laplacian / Unsharp Mask，强边缘给高增益、平坦区低增益，并在插值后的显示分辨率再锐化一次。
5. **合适的温标/配色**：自动温标把冷暖范围映射到高对比 Ironbow/Inferno，避免温标过宽导致手和背景挤在少数颜色里。
6. **硬件/固件**：使用较低噪声刷新率（8~16Hz）、确认打开 chess 修正/坏点修正，并避免镜头失焦、反光或传感器前有塑料遮挡。

Thermo Nano 默认的 `DIFF+` 已结合双边滤波 + Sobel 边沿强化 + 显示分辨率反锐化；测试时可用张开的五指在合适距离观察 `EDGE` / `DIFF+` 效果，并按 `D` 对比。

## 提升帧率（400kHz I2C）

Cardputer Zero 默认 I2C1 是 100kHz。修改 `/boot/firmware/config.txt`：

```sh
sudo cp /boot/firmware/config.txt /boot/firmware/config.txt.bak
grep -q i2c_arm_baudrate /boot/firmware/config.txt || \
  echo "dtparam=i2c_arm_baudrate=400000" | sudo tee -a /boot/firmware/config.txt
sudo reboot
```

重启后确认总线时钟为 400kHz（十六进制 `0x61a80`）：

```sh
od -An -tx1 /sys/bus/i2c/devices/i2c-1/of_node/clock-frequency
```

实测 100kHz → 6 FPS 左右，400kHz + 16Hz 刷新率 → **约 15~16 FPS**；键盘、IMU、RTC、电池等板上 I2C 设备在 400kHz 下工作正常。

## 构建

依赖：`aarch64-linux-gnu-g++`、`aarch64-linux-gnu-gcc`、`make`、`freetype2`、libcamera 0.8 头文件与库（用于双光融合）

交叉编译（在电脑上编译给 Cardputer Zero，默认 sysroot 为 `/tmp/trixie-root`）：

```sh
make clean
make -j$(nproc)
# 其他 sysroot 路径：
# make SYSROOT=/path/to/cardputer-rootfs -j$(nproc)
```

在 Cardputer Zero 上本机编译（需 `g++`、`libfreetype-dev`）：

```sh
make clean
make CROSS= -j$(nproc)
```

生成 APPLaunch 安装目录：

```sh
make applaunch
```

输出：`dist/APPLaunch/`，包含：

- `bin/thermonano`
- `applications/thermonano.desktop`
- `share/images/thermonano.png`
- `share/thermonano/fonts/`（IBM Plex Mono 字体和许可证）
- `share/thermonano/fonts/MLX90640-API-LICENSE.txt`

## 部署到 Cardputer Zero

在电脑上编译完成后：

```sh
make applaunch
scp -r dist/APPLaunch/* pi@<设备IP>:/tmp/thermonano-install/
ssh pi@<设备IP>
sudo cp -r /tmp/thermonano-install/* /usr/share/APPLaunch/
systemctl --user restart APPLaunch.service
```

安装位置：

- 程序：`/usr/share/APPLaunch/bin/thermonano`
- 启动项：`/usr/share/APPLaunch/applications/thermonano.desktop`
- 图标：`/usr/share/APPLaunch/share/images/thermonano.png`
- 字体：`/usr/share/APPLaunch/share/thermonano/fonts/`

启动 APPLaunch 后可以看到 **Thermo Nano** 图标。应用会：

1. 自动打开 `ext_5v_out`
2. 打开 `/dev/i2c-1` 并初始化 MLX90640（0x33）
3. 设置 8Hz 刷新率
4. 读取 EEPROM 校准参数并开始热成像

运行调试：

```sh
/usr/share/APPLaunch/bin/thermonano -i /dev/i2c-1 --address 0x33 -k /dev/input/eventX
```

环境变量：`THERMONANO_I2C`、`THERMONANO_INPUT`。

## 参考与致谢

本项目参考了以下开源项目的研究和实现思路：

- [Melexis mlx90640-library](https://github.com/melexis/mlx90640-library)：官方 MLX90640 API（Apache-2.0），本项目 vendored `MLX90640_API.c/h` 用于 EEPROM 校准和温度计算
- [deftio/firebrat](https://github.com/deftio/firebrat)：帧间差值自适应时域降噪、十字/3×3 中值、自动温标和噪声评估方法
- [windxiang/ESP32_hotimage](https://github.com/windxiang/ESP32_hotimage)：32×24 插值放大和热成像显示思路
- [infotronic218/esphome-mlx9060](https://github.com/infotronic218/esphome-mlx9060)：MLX 温度滤波和坏点处理经验
- [embedded-kiddie/MLX90640](https://github.com/embedded-kiddie/MLX90640)、[highdrone/Wireless-Display-Thermal-Camera](https://github.com/highdrone/Wireless-Display-Thermal-Camera)：刷新率/噪声权衡、时域平滑和热像 UI 布局参考

## 许可

- 应用源码：见仓库。
- MLX90640 API：Apache-2.0，见 `vendor/mlx90640/LICENSE.txt`。
- IBM Plex Mono 字体：OFL，见 `assets/fonts/IBM-Plex-LICENSE.txt`。
