// Linux i2c-dev glue for the Melexis MLX90640 API.
//
// The MLX90640 uses a 16-bit big-endian register address and returns
// 16-bit big-endian words. Reads are split into small chunks so every
// adapter (including the BCM2835 controller on Cardputer Zero) can
// handle the 1536-byte pixel block.

#include "MLX90640_I2C_Driver.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace {

int g_i2c_fd = -1;

}  // namespace

extern "C" {

void MLX90640_I2CInit(void) {}

int MLX90640_I2CGeneralReset(void) {
    return 0;
}

void MLX90640_I2CFreqSet(int) {}

int MLX90640_I2CRead(uint8_t slaveAddr, uint16_t startAddress,
                     uint16_t nMemAddressRead, uint16_t *data) {
    if (g_i2c_fd < 0) return -MLX90640_I2C_NACK_ERROR;
    constexpr uint16_t kChunkWords = 128;  // 256 bytes per ioctl
    uint16_t remaining = nMemAddressRead;
    uint16_t addr = startAddress;
    while (remaining > 0) {
        const uint16_t chunk =
            remaining < kChunkWords ? remaining : kChunkWords;
        uint8_t cmd[2] = {static_cast<uint8_t>(addr >> 8),
                          static_cast<uint8_t>(addr & 0xFF)};
        uint8_t rx[kChunkWords * 2] = {0};
        struct i2c_msg msgs[2];
        msgs[0].addr = slaveAddr;
        msgs[0].flags = 0;
        msgs[0].len = sizeof(cmd);
        msgs[0].buf = cmd;
        msgs[1].addr = slaveAddr;
        msgs[1].flags = I2C_M_RD;
        msgs[1].len = static_cast<uint16_t>(chunk * 2);
        msgs[1].buf = rx;
        struct i2c_rdwr_ioctl_data xfer;
        xfer.msgs = msgs;
        xfer.nmsgs = 2;
        if (ioctl(g_i2c_fd, I2C_RDWR, &xfer) < 0) {
            return -MLX90640_I2C_NACK_ERROR;
        }
        for (uint16_t i = 0; i < chunk; ++i) {
            data[i] = static_cast<uint16_t>(
                (static_cast<uint16_t>(rx[i * 2]) << 8) | rx[i * 2 + 1]);
        }
        data += chunk;
        addr = static_cast<uint16_t>(addr + chunk);
        remaining = static_cast<uint16_t>(remaining - chunk);
    }
    return MLX90640_NO_ERROR;
}

int MLX90640_I2CWrite(uint8_t slaveAddr, uint16_t writeAddress,
                      uint16_t data) {
    if (g_i2c_fd < 0) return -MLX90640_I2C_WRITE_ERROR;
    uint8_t buf[4] = {static_cast<uint8_t>(writeAddress >> 8),
                      static_cast<uint8_t>(writeAddress & 0xFF),
                      static_cast<uint8_t>(data >> 8),
                      static_cast<uint8_t>(data & 0xFF)};
    struct i2c_msg msg;
    msg.addr = slaveAddr;
    msg.flags = 0;
    msg.len = sizeof(buf);
    msg.buf = buf;
    struct i2c_rdwr_ioctl_data xfer;
    xfer.msgs = &msg;
    xfer.nmsgs = 1;
    if (ioctl(g_i2c_fd, I2C_RDWR, &xfer) < 0) {
        return -MLX90640_I2C_WRITE_ERROR;
    }
    usleep(1200);
    return MLX90640_NO_ERROR;
}

}  // extern "C"

bool mlx90640_i2c_open(const char* device) {
    if (g_i2c_fd >= 0) {
        close(g_i2c_fd);
        g_i2c_fd = -1;
    }
    g_i2c_fd = open(device, O_RDWR | O_CLOEXEC);
    return g_i2c_fd >= 0;
}

void mlx90640_i2c_close() {
    if (g_i2c_fd >= 0) {
        close(g_i2c_fd);
        g_i2c_fd = -1;
    }
}

int mlx90640_i2c_fd() {
    return g_i2c_fd;
}
