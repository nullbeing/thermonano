#include "canvas.h"
#include "enhance.h"
#include "screenshot.h"
#include "thermal.h"
#include "ui.h"
#include "visible_camera.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

volatile sig_atomic_t g_quit = 0;

void onSignal(int) { g_quit = 1; }

constexpr int kW = 320;
constexpr int kH = 170;

struct Framebuffer {
    int fd = -1;
    uint16_t* map = nullptr;
    size_t map_size = 0;
    int stride = 0;
    int width = 0;
    int height = 0;
};

bool writeTextFile(const char* path, const char* text) {
    const int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const ssize_t len = static_cast<ssize_t>(std::strlen(text));
    const ssize_t n = write(fd, text, static_cast<size_t>(len));
    close(fd);
    return n == len;
}

int readIntFile(const char* path, int fallback = -1) {
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return fallback;
    char buf[32] = {0};
    const ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return fallback;
    return std::atoi(buf);
}

std::string configPath() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    const char* home = std::getenv("HOME");
    std::string base;
    if (xdg != nullptr && *xdg != '\0') {
        base = xdg;
    } else if (home != nullptr && *home != '\0') {
        base = std::string(home) + "/.config";
    } else {
        return {};
    }
    return base + "/thermonano/config";
}

bool ensureParentDir(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    if (slash == std::string::npos || slash == 0) return true;
    const std::string dir = path.substr(0, slash);
    for (size_t i = 1; i <= dir.size(); ++i) {
        if (i != dir.size() && dir[i] != '/') continue;
        const std::string sub = dir.substr(0, i);
        if (mkdir(sub.c_str(), 0755) != 0 && errno != EEXIST) return false;
    }
    return true;
}

struct AppConfig {
    int palette = 0;
    int fusion_dx = 0;
    int fusion_dy = 0;
    int fusion_zoom = 100;
};

void clampConfig(AppConfig& cfg) {
    cfg.palette = std::clamp(cfg.palette, 0,
                             tn::ThermoUI::paletteCount() - 1);
    cfg.fusion_dx = std::clamp(cfg.fusion_dx, -60, 60);
    cfg.fusion_dy = std::clamp(cfg.fusion_dy, -60, 60);
    cfg.fusion_zoom = std::clamp(cfg.fusion_zoom, 60, 160);
}

AppConfig loadConfig() {
    AppConfig cfg;
    const std::string path = configPath();
    if (path.empty()) return cfg;
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return cfg;
    char buf[256] = {0};
    const ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return cfg;
    const char* line = buf;
    while (line != nullptr && *line != '\0') {
        const char* nl = std::strchr(line, '\n');
        const size_t len =
            nl != nullptr ? static_cast<size_t>(nl - line) : std::strlen(line);
        if (len >= 8 && std::strncmp(line, "palette=", 8) == 0) {
            cfg.palette = std::atoi(line + 8);
        } else if (len >= 10 && std::strncmp(line, "fusion_dx=", 10) == 0) {
            cfg.fusion_dx = std::atoi(line + 10);
        } else if (len >= 10 && std::strncmp(line, "fusion_dy=", 10) == 0) {
            cfg.fusion_dy = std::atoi(line + 10);
        } else if (len >= 12 && std::strncmp(line, "fusion_zoom=", 12) == 0) {
            cfg.fusion_zoom = std::atoi(line + 12);
        }
        if (nl == nullptr) break;
        line = nl + 1;
    }
    clampConfig(cfg);
    return cfg;
}

bool saveConfig(const AppConfig& input) {
    AppConfig cfg = input;
    clampConfig(cfg);
    const std::string path = configPath();
    if (path.empty() || !ensureParentDir(path)) return false;
    const std::string tmp = path + ".tmp";
    char buf[128];
    const int len = std::snprintf(
        buf, sizeof(buf),
        "palette=%d\nfusion_dx=%d\nfusion_dy=%d\nfusion_zoom=%d\n",
        cfg.palette, cfg.fusion_dx, cfg.fusion_dy, cfg.fusion_zoom);
    if (len <= 0 || len >= static_cast<int>(sizeof(buf))) return false;
    const int fd = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC,
                        0644);
    if (fd < 0) return false;
    const ssize_t n = write(fd, buf, static_cast<size_t>(len));
    close(fd);
    if (n != len) {
        unlink(tmp.c_str());
        return false;
    }
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

AppConfig currentConfig(const tn::UiState& state) {
    return AppConfig{state.palette, state.fusion_dx, state.fusion_dy,
                     state.fusion_zoom};
}

bool openFramebuffer(Framebuffer& fb) {
    const char* candidates[] = {"/dev/fb_lcd", "/dev/fb0"};
    for (const char* dev : candidates) {
        int fd = open(dev, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        struct fb_var_screeninfo vinfo {};
        struct fb_fix_screeninfo finfo {};
        if (ioctl(fd, FBIOGET_VSCREENINFO, &vinfo) < 0 ||
            ioctl(fd, FBIOGET_FSCREENINFO, &finfo) < 0) {
            close(fd);
            continue;
        }
        if (vinfo.bits_per_pixel != 16) {
            std::fprintf(stderr, "thermonano: %s is %ubpp, need 16bpp\n", dev,
                         vinfo.bits_per_pixel);
            close(fd);
            continue;
        }
        const size_t size =
            static_cast<size_t>(finfo.line_length) * vinfo.yres;
        void* map = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED,
                         fd, 0);
        if (map == MAP_FAILED) {
            close(fd);
            continue;
        }
        fb.fd = fd;
        fb.map = static_cast<uint16_t*>(map);
        fb.map_size = size;
        fb.stride = static_cast<int>(finfo.line_length / 2);
        fb.width = static_cast<int>(vinfo.xres);
        fb.height = static_cast<int>(vinfo.yres);
        std::printf("thermonano: framebuffer %s %dx%d stride %d\n", dev,
                    fb.width, fb.height, fb.stride);
        return true;
    }
    return false;
}

void blitToFb(const Framebuffer& fb, const tn::Canvas& canvas) {
    if (fb.map == nullptr) return;
    const int w = std::min(kW, fb.width);
    const int h = std::min(kH, fb.height);
    for (int y = 0; y < h; ++y) {
        std::memcpy(fb.map + static_cast<size_t>(y) * fb.stride,
                    canvas.data() + static_cast<size_t>(y) * kW,
                    static_cast<size_t>(w) * sizeof(uint16_t));
    }
}

void keepDisplayAlive(const Framebuffer& fb) {
    writeTextFile("/sys/class/backlight/backlight/brightness", "100\n");
    if (fb.fd >= 0) ioctl(fb.fd, FBIOBLANK, FB_BLANK_UNBLANK);
}

void ensureExt5v() {
    writeTextFile("/sys/class/leds/ext_5v_out/brightness", "255");
}

int openInputDevice(const std::string& forced) {
    if (!forced.empty()) {
        return open(forced.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    }
    const char* env = std::getenv("THERMONANO_INPUT");
    if (env != nullptr && *env != '\0') {
        int fd = open(env, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) return fd;
    }
    const char* by_path = "/dev/input/by-path/platform-3f804000.i2c-event";
    int fd = open(by_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) {
        std::printf("thermonano: input %s\n", by_path);
        return fd;
    }
    DIR* dir = opendir("/dev/input");
    if (dir == nullptr) return -1;
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
        if (std::strncmp(entry->d_name, "event", 5) != 0) continue;
        char path[300];
        std::snprintf(path, sizeof(path), "/dev/input/%s", entry->d_name);
        int candidate = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (candidate < 0) continue;
        char name[128] = {0};
        if (ioctl(candidate, EVIOCGNAME(sizeof(name) - 1), name) < 0) {
            name[0] = '\0';
        }
        if (std::strstr(name, "tca8418") != nullptr ||
            std::strstr(name, "Cardputer") != nullptr) {
            closedir(dir);
            std::printf("thermonano: input %s (%s)\n", path, name);
            return candidate;
        }
        close(candidate);
    }
    closedir(dir);
    return -1;
}

std::string executableDir() {
    char path[512] = {0};
    const ssize_t n = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (n <= 0) return ".";
    std::string s(path);
    const size_t slash = s.find_last_of('/');
    if (slash == std::string::npos) return ".";
    return s.substr(0, slash);
}

void updateClock(char* out, size_t size) {
    const time_t now = std::time(nullptr);
    struct tm local {};
    localtime_r(&now, &local);
    std::strftime(out, size, "%H:%M:%S", &local);
}

void computeStats(const float frame[tn::kPixels], tn::UiState& state) {
    float min_v = 1e9f;
    float max_v = -1e9f;
    float sum = 0.0f;
    int n = 0;
    state.max_x = state.max_y = state.min_x = state.min_y = 0;
    for (int y = 0; y < tn::kRows; ++y) {
        for (int x = 0; x < tn::kCols; ++x) {
            const float v = frame[y * tn::kCols + x];
            if (!std::isfinite(v) || v < -40.0f || v > 300.0f) continue;
            if (v < min_v) {
                min_v = v;
                state.min_x = x;
                state.min_y = y;
            }
            if (v > max_v) {
                max_v = v;
                state.max_x = x;
                state.max_y = y;
            }
            sum += v;
            ++n;
        }
    }
    if (n == 0) return;
    state.min_c = min_v;
    state.max_c = max_v;
    state.avg_c = sum / static_cast<float>(n);
    const float c0 = frame[11 * tn::kCols + 15];
    const float c1 = frame[11 * tn::kCols + 16];
    const float c2 = frame[12 * tn::kCols + 15];
    const float c3 = frame[12 * tn::kCols + 16];
    state.center_c = (c0 + c1 + c2 + c3) * 0.25f;
}

void updateRange(tn::UiState& state, bool snap) {
    float vals[tn::kPixels];
    int n = 0;
    for (int i = 0; i < tn::kPixels; ++i) {
        const float v = state.frame[i];
        if (std::isfinite(v) && v > -40.0f && v < 300.0f) vals[n++] = v;
    }
    if (n < 16) return;
    std::sort(vals, vals + n);
    float lo = vals[n * 2 / 100];
    float hi = vals[n * 98 / 100];
    float span = hi - lo;
    if (span < 6.0f) {
        const float mid = (lo + hi) * 0.5f;
        lo = mid - 3.0f;
        hi = mid + 3.0f;
        span = 6.0f;
    }
    if (snap) {
        state.range_lo = lo;
        state.range_hi = hi;
    } else {
        state.range_lo += (lo - state.range_lo) * 0.22f;
        state.range_hi += (hi - state.range_hi) * 0.22f;
    }
    if (state.range_hi - state.range_lo < 4.0f) {
        state.range_hi = state.range_lo + 4.0f;
    }
}

void printUsage() {
    std::printf(
        "thermonano - MLX90640 thermal camera for Cardputer Zero\n"
        "usage: thermonano [-k input_device] [-i i2c_device] [--address hex]\n"
        "keys: H help, D filter (DIFF+/DIFF/EDGE/RAW), N palette, "
        "A range, F freeze, M cycle (fusion/full), P/Fn+P screenshot, "
        "Esc help/back, hold Esc exit\n");
}

}  // namespace

int main(int argc, char* argv[]) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::string input_override;
    std::string i2c_dev = "/dev/i2c-1";
    uint8_t i2c_addr = 0x33;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-k" && i + 1 < argc) {
            input_override = argv[++i];
        } else if (arg == "-i" && i + 1 < argc) {
            i2c_dev = argv[++i];
        } else if (arg == "--address" && i + 1 < argc) {
            i2c_addr = static_cast<uint8_t>(std::strtoul(argv[++i], nullptr, 0));
        } else if (arg == "-h" || arg == "--help") {
            printUsage();
            return 0;
        } else {
            std::fprintf(stderr, "thermonano: unknown argument %s\n", argv[i]);
            printUsage();
            return 2;
        }
    }
    const char* env_i2c = std::getenv("THERMONANO_I2C");
    if (env_i2c != nullptr && *env_i2c != '\0') i2c_dev = env_i2c;
    const char* env_input = std::getenv("THERMONANO_INPUT");
    if (env_input != nullptr && *env_input != '\0' && input_override.empty()) {
        input_override = env_input;
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::signal(SIGHUP, onSignal);

    // Start the visible camera before display/font setup so FUSION is ready
    // as early as possible after launch.
    tn::VisibleCamera visible_camera;
    visible_camera.start();

    Framebuffer fb;
    if (!openFramebuffer(fb)) {
        std::fprintf(stderr, "thermonano: cannot open framebuffer\n");
        return 1;
    }

    ensureExt5v();
    keepDisplayAlive(fb);
    usleep(150000);

    tn::ThermoUI ui;
    const std::string exe_dir = executableDir();
    std::vector<std::string> font_dirs = {
        "/usr/share/fonts/opentype/noto",
        exe_dir + "/../share/thermonano/fonts",
        "/usr/share/APPLaunch/share/thermonano/fonts",
        "/usr/share/fonts/truetype/ibm-plex",
        "/usr/share/APPLaunch/share/font",
        "/usr/share/fonts/truetype/dejavu",
        exe_dir + "/../assets/fonts",
        exe_dir + "/assets/fonts",
        "assets/fonts",
    };
    if (!ui.loadFonts(font_dirs)) {
        std::fprintf(stderr,
                     "thermonano: fonts missing; install fonts to "
                     "/usr/share/APPLaunch/share/thermonano/fonts\n");
    }

    const int input_fd = openInputDevice(input_override);
    if (input_fd < 0) {
        std::fprintf(stderr, "thermonano: no keyboard input device\n");
    }

    tn::MlxCamera camera;
    tn::ImageEnhancer enhancer;
    tn::UiState state;
    {
        const AppConfig cfg = loadConfig();
        state.palette = cfg.palette;
        state.fusion_dx = cfg.fusion_dx;
        state.fusion_dy = cfg.fusion_dy;
        state.fusion_zoom = cfg.fusion_zoom;
    }
    std::printf("thermonano: palette %d (%s) align=%+d,%+d zoom=%d%%\n",
                state.palette, tn::ThermoUI::paletteName(state.palette),
                state.fusion_dx, state.fusion_dy, state.fusion_zoom);
    tn::Canvas canvas(kW, kH);
    tn::ThermalFrame raw_frame;

    const auto start_time = std::chrono::steady_clock::now();
    const auto nowSeconds = [&]() {
        return std::chrono::duration<double>(
                   std::chrono::steady_clock::now() - start_time)
            .count();
    };

    bool sensor_ready = false;
    std::string sensor_error;
    double next_sensor_try = 0.0;
    bool range_snap = true;
    double last_clock = -10.0;
    double last_battery = -10.0;
    double last_keepalive = -10.0;
    double last_frame_time = -10.0;
    double last_fps_time = 0.0;
    int fps_frames = 0;
    int error_streak = 0;
    bool esc_down = false;
    double esc_down_at = 0.0;
    bool printed_first_frame = false;
    double next_ui_tick = 0.0;
    bool screenshot_requested = false;
    double toast_until = -1.0;
    bool toast_ok = true;
    std::string toast_text;
    uint64_t visible_seq = 0;
    std::vector<uint16_t> visible_frame;
    int visible_w = 0;
    int visible_h = 0;
    bool fusion_ready_logged = false;

    while (!g_quit) {
        const double now = nowSeconds();

        // Keyboard.
        if (input_fd >= 0) {
            struct input_event ev;
            while (read(input_fd, &ev, sizeof(ev)) ==
                   static_cast<ssize_t>(sizeof(ev))) {
                if (ev.type != EV_KEY) continue;
                if (ev.code == KEY_ESC) {
                    if (ev.value == 1) {
                        esc_down = true;
                        esc_down_at = now;
                    } else if (ev.value == 0 && esc_down) {
                        const double held = now - esc_down_at;
                        esc_down = false;
                        if (held >= 0.70) {
                            g_quit = 1;
                            break;
                        }
                        state.help = !state.help;
                    }
                    continue;
                }
                if (ev.value != 1) continue;
                if (ev.code == KEY_H || ev.code == KEY_HELP) {
                    state.help = !state.help;
                } else if (ev.code == KEY_D) {
                    const int next =
                        (static_cast<int>(state.mode) + 1) %
                        tn::diffModeCount();
                    state.mode = static_cast<tn::DiffMode>(next);
                    enhancer.setMode(state.mode);
                    range_snap = true;
                } else if (ev.code == KEY_N || ev.code == KEY_C) {
                    state.palette =
                        (state.palette + 1) % tn::ThermoUI::paletteCount();
                    if (!saveConfig(currentConfig(state))) {
                        std::fprintf(stderr,
                                     "thermonano: cannot save palette config\n");
                    }
                } else if (state.fusion && state.fullscreen &&
                           (ev.code == KEY_J || ev.code == KEY_L ||
                            ev.code == KEY_I || ev.code == KEY_K ||
                            ev.code == KEY_U || ev.code == KEY_O)) {
                    if (ev.code == KEY_J) state.fusion_dx -= 2;
                    if (ev.code == KEY_L) state.fusion_dx += 2;
                    if (ev.code == KEY_I) state.fusion_dy -= 2;
                    if (ev.code == KEY_K) state.fusion_dy += 2;
                    if (ev.code == KEY_U) state.fusion_zoom -= 2;
                    if (ev.code == KEY_O) state.fusion_zoom += 2;
                    state.fusion_dx = std::clamp(state.fusion_dx, -60, 60);
                    state.fusion_dy = std::clamp(state.fusion_dy, -60, 60);
                    state.fusion_zoom = std::clamp(state.fusion_zoom, 60, 160);
                    if (!saveConfig(currentConfig(state))) {
                        std::fprintf(stderr,
                                     "thermonano: cannot save fusion config\n");
                    }
                    char msg[64];
                    std::snprintf(msg, sizeof(msg),
                                  "ALIGN X%+d Y%+d Z%d", state.fusion_dx,
                                  state.fusion_dy, state.fusion_zoom);
                    toast_text = msg;
                    toast_ok = true;
                    toast_until = now + 1.2;
                } else if (ev.code == KEY_A) {
                    state.auto_range = !state.auto_range;
                    range_snap = true;
                } else if (ev.code == KEY_X) {
                    camera.setFlipH(!camera.flipH());
                    enhancer.reset();
                    range_snap = true;
                } else if (ev.code == KEY_F) {
                    state.freeze = !state.freeze;
                    if (!state.freeze) {
                        enhancer.reset();
                        range_snap = true;
                    }
                } else if (ev.code == KEY_M) {
                    // Cycle: normal -> fullscreen fusion -> fullscreen thermal
                    // -> normal. One press opens the pre-warmed camera.
                    if (!state.fullscreen) {
                        state.fullscreen = true;
                        state.fusion = true;
                        std::printf("thermonano: FUSION selected at %.2fs\n",
                                    now);
                    } else if (state.fusion) {
                        state.fusion = false;
                    } else {
                        state.fullscreen = false;
                        state.fusion = false;
                    }
                } else if (ev.code == KEY_P || ev.code == KEY_F12 ||
                           ev.code == KEY_SYSRQ || ev.code == KEY_PRINT) {
                    screenshot_requested = true;
                }
            }
        }
        if (g_quit) break;

        // Sensor init / retry.
        if (!sensor_ready && now >= next_sensor_try) {
            std::string err;
            if (camera.init(i2c_dev.c_str(), i2c_addr, err)) {
                sensor_ready = true;
                sensor_error.clear();
                error_streak = 0;
                enhancer.reset();
                range_snap = true;
                std::printf("thermonano: MLX90640 ready on %s @ 0x%02X\n",
                            i2c_dev.c_str(), i2c_addr);
            } else {
                sensor_error = err;
                next_sensor_try = now + 1.0;
                if (state.sensor_error != err) {
                    std::fprintf(stderr, "thermonano: MLX90640: %s\n",
                                 err.c_str());
                }
            }
        }

        bool new_frame = false;
        if (sensor_ready && !state.freeze) {
            std::string err;
            if (camera.readFrame(raw_frame, err)) {
                error_streak = 0;
                if (!printed_first_frame) {
                    std::printf("thermonano: first MLX90640 frame received\n");
                    printed_first_frame = true;
                }
                if (raw_frame.full_ready) {
                    float enhanced[tn::kPixels];
                    float delta = 0.0f;
                    enhancer.process(raw_frame.temp, enhanced, delta);
                    bool has_valid = false;
                    for (int i = 0; i < tn::kPixels; ++i) {
                        const float v = enhanced[i];
                        if (std::isfinite(v) && v > -40.0f && v < 300.0f) {
                            has_valid = true;
                            break;
                        }
                    }
                    if (!has_valid) continue;
                    std::memcpy(state.frame, enhanced, sizeof(enhanced));
                    state.frame_delta = delta;
                    state.ambient_c = raw_frame.ambient_c;
                    state.vdd = raw_frame.vdd;
                    state.full_ready = true;
                    computeStats(state.frame, state);
                    if (state.auto_range) {
                        updateRange(state, range_snap);
                        range_snap = false;
                    }
                    const double frame_dt =
                        now - last_frame_time;
                    if (frame_dt > 0.04) {
                        last_frame_time = now;
                        ++fps_frames;
                    }
                    if (now - last_fps_time >= 1.0) {
                        state.fps =
                            static_cast<float>(fps_frames) /
                            static_cast<float>(std::max(0.001, now -
                                                                   last_fps_time));
                        fps_frames = 0;
                        last_fps_time = now;
                    }
                    new_frame = true;
                }
            } else {
                ++error_streak;
                sensor_error = err;
                if (error_streak >= 4) {
                    camera.close();
                    sensor_ready = false;
                    state.full_ready = false;
                    state.sensor_ready = false;
                    next_sensor_try = now + 1.0;
                    std::fprintf(stderr, "thermonano: sensor lost: %s\n",
                                 err.c_str());
                }
            }
        }

        // Housekeeping at 30 Hz or whenever a frame arrived.
        if (new_frame || now >= next_ui_tick) {
            next_ui_tick = now + 0.033;
            if (now - last_clock >= 0.20) {
                updateClock(state.clock, sizeof(state.clock));
                last_clock = now;
            }
            if (now - last_battery >= 2.0) {
                state.battery = readIntFile(
                    "/sys/class/power_supply/bq27220-0/capacity", -1);
                last_battery = now;
            }
            if (now - last_keepalive >= 1.0) {
                ensureExt5v();
                keepDisplayAlive(fb);
                last_keepalive = now;
            }
            const bool fusion_mode = state.fusion && state.fullscreen;
            if (fusion_mode) {
                const uint64_t seq = visible_camera.frameSequence();
                if (seq != visible_seq) {
                    visible_seq = seq;
                    if (!visible_camera.snapshot(visible_frame, visible_w,
                                                 visible_h)) {
                        visible_frame.clear();
                        visible_w = visible_h = 0;
                    }
                }
            }
            state.sensor_ready = sensor_ready;
            state.sensor_error = sensor_error;
            state.visible_ready = fusion_mode && !visible_frame.empty();
            if (state.visible_ready && !fusion_ready_logged) {
                fusion_ready_logged = true;
                std::printf("thermonano: fusion ready at %.2fs\n", now);
            } else if (!fusion_mode) {
                fusion_ready_logged = false;
            }
            state.visible_error = fusion_mode && !state.visible_ready &&
                                  !visible_camera.lastError().empty();
            state.visible_rgb =
                state.visible_ready ? visible_frame.data() : nullptr;
            state.visible_w = state.visible_ready ? visible_w : 0;
            state.visible_h = state.visible_ready ? visible_h : 0;
            state.now = now;
            ui.render(canvas, state);
            if (screenshot_requested) {
                screenshot_requested = false;
                const std::string path = tn::saveScreenshot(canvas);
                if (!path.empty()) {
                    std::printf("thermonano: screenshot %s\n", path.c_str());
                    toast_ok = true;
                    toast_text = "SCREENSHOT SAVED";
                } else {
                    std::fprintf(stderr, "thermonano: screenshot failed\n");
                    toast_ok = false;
                    toast_text = "SCREENSHOT FAILED";
                }
                toast_until = now + 1.6;
            }
            if (now < toast_until) {
                ui.drawToast(canvas, toast_text.c_str(), toast_ok);
            }
            blitToFb(fb, canvas);
        }

        if (!sensor_ready) {
            // Keep UI responsive while retrying.
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        } else if (state.freeze) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }

    if (input_fd >= 0) close(input_fd);
    visible_camera.stop();
    camera.close();
    if (fb.map != nullptr) munmap(fb.map, fb.map_size);
    if (fb.fd >= 0) close(fb.fd);
    std::printf("thermonano: exit\n");
    return 0;
}
