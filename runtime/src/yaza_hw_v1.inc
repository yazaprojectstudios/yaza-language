/*
 * YAZA Hardware I/O Runtime v1 (Serial/UART/RS-485 on POSIX + Linux SocketCAN, I2C, SPI, GPIO).
 * Bounded mutex-protected handle table with generation checks and strict argument validation.
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

#if defined(__linux__)
#include <linux/can.h>
#include <linux/can/raw.h>
#include <linux/gpio.h>
#include <linux/i2c-dev.h>
#include <linux/serial.h>
#include <linux/spi/spidev.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#endif

#define YAZA_HW_V1_MAX_HANDLES 128
#define YAZA_HW_V1_KIND_SERIAL 1
#define YAZA_HW_V1_KIND_CAN    2
#define YAZA_HW_V1_KIND_I2C    3
#define YAZA_HW_V1_KIND_SPI    4
#define YAZA_HW_V1_KIND_GPIO   5

typedef struct YazaHwSlotV1 {
    int fd;
    uint32_t generation;
    int32_t active;
    int32_t kind;
    uint32_t spi_speed_hz;
    uint8_t spi_mode;
} YazaHwSlotV1;

static pthread_mutex_t yaza_hw_v1_mutex = PTHREAD_MUTEX_INITIALIZER;
static YazaHwSlotV1 yaza_hw_v1_slots[YAZA_HW_V1_MAX_HANDLES];

static int yaza_hw_v1_unpack_handle(int64_t packed, uint32_t *out_idx, uint32_t *out_gen) {
    if (packed <= 0) return 0;
    uint64_t raw = (uint64_t)packed;
    uint32_t idx_p1 = (uint32_t)(raw & 0xffffU);
    uint32_t gen = (uint32_t)(raw >> 16);
    if (idx_p1 == 0 || idx_p1 > YAZA_HW_V1_MAX_HANDLES || gen == 0) return 0;
    *out_idx = idx_p1 - 1U;
    *out_gen = gen;
    return 1;
}

#if !defined(_WIN32)
static int64_t yaza_hw_v1_pack_handle(uint32_t index, uint32_t generation) {
    return ((int64_t)(generation & 0x7fffffffU) << 16) | (int64_t)(index + 1U);
}

static int yaza_hw_v1_baud_to_speed(int64_t baud, speed_t *out_speed) {
    switch (baud) {
        case 9600:   *out_speed = B9600;   return 1;
        case 19200:  *out_speed = B19200;  return 1;
        case 38400:  *out_speed = B38400;  return 1;
        case 57600:  *out_speed = B57600;  return 1;
        case 115200: *out_speed = B115200; return 1;
#ifdef B230400
        case 230400: *out_speed = B230400; return 1;
#endif
#ifdef B460800
        case 460800: *out_speed = B460800; return 1;
#endif
#ifdef B921600
        case 921600: *out_speed = B921600; return 1;
#endif
        default: return 0;
    }
}

static int64_t yaza_hw_v1_store_slot(int fd, int32_t kind, uint32_t spi_speed_hz, uint8_t spi_mode) {
    int64_t handle = 0;
    pthread_mutex_lock(&yaza_hw_v1_mutex);
    for (uint32_t i = 0; i < YAZA_HW_V1_MAX_HANDLES; ++i) {
        if (!yaza_hw_v1_slots[i].active) {
            uint32_t gen = yaza_hw_v1_slots[i].generation + 1U;
            if (gen == 0 || gen > 0x7fffffffU) gen = 1U;
            yaza_hw_v1_slots[i].fd = fd;
            yaza_hw_v1_slots[i].generation = gen;
            yaza_hw_v1_slots[i].active = 1;
            yaza_hw_v1_slots[i].kind = kind;
            yaza_hw_v1_slots[i].spi_speed_hz = spi_speed_hz;
            yaza_hw_v1_slots[i].spi_mode = spi_mode;
            handle = yaza_hw_v1_pack_handle(i, gen);
            break;
        }
    }
    pthread_mutex_unlock(&yaza_hw_v1_mutex);
    return handle;
}

static int yaza_hw_v1_poll_fd(int fd, short events, int timeout_ms) {
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = events;
    pfd.revents = 0;
    for (;;) {
        int rc = poll(&pfd, 1, timeout_ms);
        if (rc < 0 && errno == EINTR) continue;
        return rc;
    }
}

static int yaza_hw_v1_serial_write_all(int fd, const unsigned char *tx, uint64_t tx_len, int64_t deadline_ms) {
    uint64_t sent = 0;
    while (sent < tx_len) {
        int64_t rem = deadline_ms - yaza_rt_v1_monotonic_ms();
        if (rem <= 0) return -2;
        int poll_ms = rem > 60000 ? 60000 : (int)rem;
        int pr = yaza_hw_v1_poll_fd(fd, POLLOUT, poll_ms);
        if (pr == 0) return -2;
        if (pr < 0) return -1;
        ssize_t n = write(fd, tx + sent, (size_t)(tx_len - sent));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            return -1;
        }
        if (n == 0) return -1;
        sent += (uint64_t)n;
    }
    return 0;
}

static int64_t yaza_hw_v1_serial_read(int fd, unsigned char *buf, int64_t rx_len, int64_t deadline_ms) {
    int64_t got = 0;
    while (got < rx_len) {
        int64_t rem = deadline_ms - yaza_rt_v1_monotonic_ms();
        if (rem <= 0) break;
        /* Once at least one byte arrives, use a short 50ms inter-byte deadline */
        int poll_ms = rem > 60000 ? 60000 : (int)rem;
        if (got > 0 && poll_ms > 50) poll_ms = 50;
        int pr = yaza_hw_v1_poll_fd(fd, POLLIN, poll_ms);
        if (pr == 0) break;
        if (pr < 0) {
            if (got > 0) break;
            return -1;
        }
        ssize_t n = read(fd, buf + got, (size_t)(rx_len - got));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            if (got > 0) break;
            return -1;
        }
        if (n == 0) break;
        got += (int64_t)n;
    }
    return got;
}
#endif

int32_t yaza_hw_v1_open(int64_t kind, const YazaTextV1 *path,
                        int64_t a0, int64_t a1, int64_t a2,
                        int64_t *out_handle, char **out_error) {
    if (out_handle == NULL || out_error == NULL) return 0;
    *out_handle = 0;
    *out_error = NULL;
    if (path == NULL || path->data == NULL || path->length < 1 || path->length > 4095 ||
        memchr(path->data, '\0', (size_t)path->length) != NULL) {
        *out_error = (char *)"hw_open: invalid device path";
        return 0;
    }
#if defined(_WIN32)
    (void)kind; (void)a0; (void)a1; (void)a2;
    *out_error = (char *)"hw_open: POSIX/Linux hardware I/O is unavailable on Windows";
    return 0;
#else
    char cpath[4096];
    memcpy(cpath, path->data, (size_t)path->length);
    cpath[path->length] = '\0';

    if (kind == YAZA_HW_V1_KIND_SERIAL) {
        speed_t spd = B115200;
        if (!yaza_hw_v1_baud_to_speed(a0, &spd)) {
            *out_error = (char *)"hw_open: unsupported serial baud rate";
            return 0;
        }
        if (a1 < 0 || a1 > 2) {
            *out_error = (char *)"hw_open: invalid serial parity (0=N,1=E,2=O)";
            return 0;
        }
        int fd = open(cpath, O_RDWR | O_NOCTTY | O_NONBLOCK);
        if (fd < 0) {
            *out_error = (char *)"hw_open: failed to open serial device";
            return 0;
        }
        struct termios tio;
        memset(&tio, 0, sizeof(tio));
        if (tcgetattr(fd, &tio) != 0) {
            close(fd);
            *out_error = (char *)"hw_open: tcgetattr failed on serial device";
            return 0;
        }
        tio.c_iflag &= (tcflag_t)~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
        tio.c_oflag &= (tcflag_t)~OPOST;
        tio.c_lflag &= (tcflag_t)~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
        tio.c_cflag &= (tcflag_t)~(CSIZE | PARENB | PARODD | CSTOPB);
        tio.c_cflag |= (tcflag_t)(CS8 | CREAD | CLOCAL);
        if (a1 == 1) {
            tio.c_cflag |= (tcflag_t)PARENB;
        } else if (a1 == 2) {
            tio.c_cflag |= (tcflag_t)(PARENB | PARODD);
        }
        tio.c_cc[VMIN] = 0;
        tio.c_cc[VTIME] = 0;
        if (cfsetispeed(&tio, spd) != 0 || cfsetospeed(&tio, spd) != 0 ||
            tcsetattr(fd, TCSANOW, &tio) != 0) {
            close(fd);
            *out_error = (char *)"hw_open: failed to configure serial termios";
            return 0;
        }
#if defined(__linux__)
        if (a2 == 1) {
            struct serial_rs485 rs485conf;
            memset(&rs485conf, 0, sizeof(rs485conf));
            rs485conf.flags |= SER_RS485_ENABLED | SER_RS485_RTS_ON_SEND;
            if (ioctl(fd, TIOCSRS485, &rs485conf) < 0) {
                close(fd);
                *out_error = (char *)"hw_open: TIOCSRS485 failed on serial device";
                return 0;
            }
        }
#else
        (void)a2;
#endif
        int64_t h = yaza_hw_v1_store_slot(fd, YAZA_HW_V1_KIND_SERIAL, 0U, 0U);
        if (h == 0) {
            close(fd);
            *out_error = (char *)"hw_open: hardware handle table full (max 128)";
            return 0;
        }
        *out_handle = h;
        return 1;
    }

#if defined(__linux__)
    if (kind == YAZA_HW_V1_KIND_CAN) {
        int fd = socket(PF_CAN, SOCK_RAW, CAN_RAW);
        if (fd < 0) {
            *out_error = (char *)"hw_open: SocketCAN socket creation failed";
            return 0;
        }
        struct ifreq ifr;
        memset(&ifr, 0, sizeof(ifr));
        size_t nlen = (size_t)path->length;
        if (nlen >= sizeof(ifr.ifr_name)) {
            close(fd);
            *out_error = (char *)"hw_open: CAN interface name too long";
            return 0;
        }
        memcpy(ifr.ifr_name, cpath, nlen);
        ifr.ifr_name[nlen] = '\0';
        if (ioctl(fd, SIOCGIFINDEX, &ifr) < 0) {
            close(fd);
            *out_error = (char *)"hw_open: CAN interface lookup failed";
            return 0;
        }
        struct sockaddr_can addr;
        memset(&addr, 0, sizeof(addr));
        addr.can_family = AF_CAN;
        addr.can_ifindex = ifr.ifr_ifindex;
        if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
            close(fd);
            *out_error = (char *)"hw_open: SocketCAN bind failed";
            return 0;
        }
        int fl = fcntl(fd, F_GETFL, 0);
        if (fl >= 0) (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        int64_t h = yaza_hw_v1_store_slot(fd, YAZA_HW_V1_KIND_CAN, 0U, 0U);
        if (h == 0) {
            close(fd);
            *out_error = (char *)"hw_open: hardware handle table full";
            return 0;
        }
        *out_handle = h;
        return 1;
    }
    if (kind == YAZA_HW_V1_KIND_I2C) {
        if (a0 < 0 || a0 > 127) {
            *out_error = (char *)"hw_open: I2C 7-bit address out of range";
            return 0;
        }
        int fd = open(cpath, O_RDWR);
        if (fd < 0) {
            *out_error = (char *)"hw_open: failed to open I2C device";
            return 0;
        }
        if (ioctl(fd, I2C_SLAVE, (unsigned long)a0) < 0) {
            close(fd);
            *out_error = (char *)"hw_open: I2C_SLAVE ioctl failed";
            return 0;
        }
        int64_t h = yaza_hw_v1_store_slot(fd, YAZA_HW_V1_KIND_I2C, 0U, 0U);
        if (h == 0) {
            close(fd);
            *out_error = (char *)"hw_open: hardware handle table full";
            return 0;
        }
        *out_handle = h;
        return 1;
    }
    if (kind == YAZA_HW_V1_KIND_SPI) {
        uint8_t mode = (uint8_t)(a0 & 3);
        uint8_t bits = 8;
        uint32_t speed = (a1 > 0 && a1 <= 100000000) ? (uint32_t)a1 : 1000000U;
        int fd = open(cpath, O_RDWR);
        if (fd < 0) {
            *out_error = (char *)"hw_open: failed to open SPI device";
            return 0;
        }
        if (ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0 ||
            ioctl(fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 ||
            ioctl(fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) < 0) {
            close(fd);
            *out_error = (char *)"hw_open: SPI configuration ioctl failed";
            return 0;
        }
        int64_t h = yaza_hw_v1_store_slot(fd, YAZA_HW_V1_KIND_SPI, speed, mode);
        if (h == 0) {
            close(fd);
            *out_error = (char *)"hw_open: hardware handle table full";
            return 0;
        }
        *out_handle = h;
        return 1;
    }
    if (kind == YAZA_HW_V1_KIND_GPIO) {
        if (a0 < 0 || a0 > 1024) {
            *out_error = (char *)"hw_open: GPIO line offset out of range";
            return 0;
        }
        int chip_fd = open(cpath, O_RDONLY);
        if (chip_fd < 0) {
            *out_error = (char *)"hw_open: failed to open GPIO chip";
            return 0;
        }
        struct gpiohandle_request req;
        memset(&req, 0, sizeof(req));
        req.lineoffsets[0] = (uint32_t)a0;
        req.flags = (a1 != 0) ? GPIOHANDLE_REQUEST_OUTPUT : GPIOHANDLE_REQUEST_INPUT;
        req.lines = 1;
        req.default_values[0] = 0;
        snprintf(req.consumer_label, sizeof(req.consumer_label), "yaza-hw");
        int rc = ioctl(chip_fd, GPIO_GET_LINEHANDLE_IOCTL, &req);
        close(chip_fd);
        if (rc < 0 || req.fd < 0) {
            *out_error = (char *)"hw_open: GPIO_GET_LINEHANDLE_IOCTL failed";
            return 0;
        }
        int64_t h = yaza_hw_v1_store_slot(req.fd, YAZA_HW_V1_KIND_GPIO, 0U, 0U);
        if (h == 0) {
            close(req.fd);
            *out_error = (char *)"hw_open: hardware handle table full";
            return 0;
        }
        *out_handle = h;
        return 1;
    }
#else
    if (kind == YAZA_HW_V1_KIND_CAN) {
        *out_error = (char *)"hw_open: SocketCAN requires Linux AF_CAN";
        return 0;
    }
    if (kind == YAZA_HW_V1_KIND_I2C) {
        *out_error = (char *)"hw_open: I2C ioctl requires Linux i2c-dev";
        return 0;
    }
    if (kind == YAZA_HW_V1_KIND_SPI) {
        *out_error = (char *)"hw_open: SPI ioctl requires Linux spidev";
        return 0;
    }
    if (kind == YAZA_HW_V1_KIND_GPIO) {
        *out_error = (char *)"hw_open: GPIO character device requires Linux gpiochip";
        return 0;
    }
#endif
    *out_error = (char *)"hw_open: unknown hardware device kind";
    return 0;
#endif
}

int32_t yaza_hw_v1_xfer(int64_t handle, int64_t op,
                        const unsigned char *tx, uint64_t tx_len,
                        int64_t rx_len, int64_t timeout_ms,
                        YazaBytesV1 *out_bytes, char **out_error) {
    if (out_bytes == NULL || out_error == NULL) return 0;
    out_bytes->data = NULL;
    out_bytes->length = 0;
    *out_error = NULL;
    if (rx_len < 0 || rx_len > 1048576 || timeout_ms < 1 || timeout_ms > 60000) {
        *out_error = (char *)"hw_xfer: invalid rx_len (0..1048576) or timeout_ms (1..60000)";
        return 0;
    }
    uint32_t idx = 0, gen = 0;
    if (!yaza_hw_v1_unpack_handle(handle, &idx, &gen)) {
        *out_error = (char *)"hw_xfer: invalid or closed hardware handle";
        return 0;
    }
#if defined(_WIN32)
    (void)op; (void)tx; (void)tx_len;
    *out_error = (char *)"hw_xfer: unavailable on Windows";
    return 0;
#else
    int fd = -1;
    int32_t kind = 0;
    uint32_t spi_speed = 0;
    pthread_mutex_lock(&yaza_hw_v1_mutex);
    if (yaza_hw_v1_slots[idx].active && yaza_hw_v1_slots[idx].generation == gen) {
        fd = yaza_hw_v1_slots[idx].fd;
        kind = yaza_hw_v1_slots[idx].kind;
        spi_speed = yaza_hw_v1_slots[idx].spi_speed_hz;
    }
    pthread_mutex_unlock(&yaza_hw_v1_mutex);
    (void)spi_speed;
    if (fd < 0) {
        *out_error = (char *)"hw_xfer: hardware handle is closed";
        return 0;
    }
    int64_t deadline = yaza_rt_v1_monotonic_ms() + timeout_ms;

    if (kind == YAZA_HW_V1_KIND_SERIAL) {
        if (op == 1 || op == 3) {
            if (tx_len > 0 && tx != NULL) {
                int wrc = yaza_hw_v1_serial_write_all(fd, tx, tx_len, deadline);
                if (wrc == -2) {
                    *out_error = (char *)"hw_xfer: serial write timeout";
                    return 0;
                }
                if (wrc < 0) {
                    *out_error = (char *)"hw_xfer: serial write failed";
                    return 0;
                }
            }
            if (op == 1) return 1;
        }
        if (op == 2 || op == 3) {
            if (rx_len == 0) return 1;
            unsigned char *tmp = (unsigned char *)malloc((size_t)rx_len);
            if (tmp == NULL) {
                *out_error = (char *)"hw_xfer: out of memory";
                return 0;
            }
            int64_t got = yaza_hw_v1_serial_read(fd, tmp, rx_len, deadline);
            if (got < 0) {
                free(tmp);
                *out_error = (char *)"hw_xfer: serial read failed";
                return 0;
            }
            if (got == 0) {
                free(tmp);
                *out_error = (char *)"hw_xfer: serial read timeout";
                return 0;
            }
            unsigned char *dst = (unsigned char *)yaza_rt_v1_alloc((uint64_t)got);
            memcpy(dst, tmp, (size_t)got);
            free(tmp);
            out_bytes->data = dst;
            out_bytes->length = (uint64_t)got;
            return 1;
        }
        *out_error = (char *)"hw_xfer: invalid serial op";
        return 0;
    }

#if defined(__linux__)
    if (kind == YAZA_HW_V1_KIND_CAN) {
        if (op == 1) {
            if (tx_len != 16 || tx == NULL) {
                *out_error = (char *)"hw_xfer: SocketCAN frame must be 16 bytes";
                return 0;
            }
            int pr = yaza_hw_v1_poll_fd(fd, POLLOUT, (int)timeout_ms);
            if (pr <= 0) {
                *out_error = (char *)"hw_xfer: SocketCAN write timeout";
                return 0;
            }
            ssize_t n = write(fd, tx, 16);
            if (n != 16) {
                *out_error = (char *)"hw_xfer: SocketCAN write failed";
                return 0;
            }
            return 1;
        }
        if (op == 2) {
            int pr = yaza_hw_v1_poll_fd(fd, POLLIN, (int)timeout_ms);
            if (pr <= 0) {
                *out_error = (char *)"hw_xfer: SocketCAN read timeout";
                return 0;
            }
            unsigned char frame[16];
            ssize_t n = read(fd, frame, 16);
            if (n != 16) {
                *out_error = (char *)"hw_xfer: SocketCAN read failed";
                return 0;
            }
            unsigned char *dst = (unsigned char *)yaza_rt_v1_alloc(16);
            memcpy(dst, frame, 16);
            out_bytes->data = dst;
            out_bytes->length = 16;
            return 1;
        }
        *out_error = (char *)"hw_xfer: invalid SocketCAN op";
        return 0;
    }
    if (kind == YAZA_HW_V1_KIND_I2C) {
        if ((op == 1 || op == 3) && tx_len > 0 && tx != NULL) {
            ssize_t n = write(fd, tx, (size_t)tx_len);
            if (n != (ssize_t)tx_len) {
                *out_error = (char *)"hw_xfer: I2C write failed";
                return 0;
            }
        }
        if ((op == 2 || op == 3) && rx_len > 0) {
            unsigned char *tmp = (unsigned char *)malloc((size_t)rx_len);
            if (tmp == NULL) {
                *out_error = (char *)"hw_xfer: out of memory";
                return 0;
            }
            ssize_t n = read(fd, tmp, (size_t)rx_len);
            if (n <= 0) {
                free(tmp);
                *out_error = (char *)"hw_xfer: I2C read failed";
                return 0;
            }
            unsigned char *dst = (unsigned char *)yaza_rt_v1_alloc((uint64_t)n);
            memcpy(dst, tmp, (size_t)n);
            free(tmp);
            out_bytes->data = dst;
            out_bytes->length = (uint64_t)n;
        }
        return 1;
    }
    if (kind == YAZA_HW_V1_KIND_SPI) {
        if (tx_len == 0 || tx == NULL || tx_len > 1048576) {
            *out_error = (char *)"hw_xfer: SPI transfer length must be 1..1048576";
            return 0;
        }
        unsigned char *rx_tmp = (unsigned char *)calloc(1, (size_t)tx_len);
        if (rx_tmp == NULL) {
            *out_error = (char *)"hw_xfer: out of memory";
            return 0;
        }
        struct spi_ioc_transfer tr;
        memset(&tr, 0, sizeof(tr));
        tr.tx_buf = (uintptr_t)tx;
        tr.rx_buf = (uintptr_t)rx_tmp;
        tr.len = (uint32_t)tx_len;
        tr.speed_hz = spi_speed;
        tr.bits_per_word = 8;
        if (ioctl(fd, SPI_IOC_MESSAGE(1), &tr) < 1) {
            free(rx_tmp);
            *out_error = (char *)"hw_xfer: SPI_IOC_MESSAGE failed";
            return 0;
        }
        unsigned char *dst = (unsigned char *)yaza_rt_v1_alloc(tx_len);
        memcpy(dst, rx_tmp, (size_t)tx_len);
        free(rx_tmp);
        out_bytes->data = dst;
        out_bytes->length = tx_len;
        return 1;
    }
    if (kind == YAZA_HW_V1_KIND_GPIO) {
        struct gpiohandle_data data;
        memset(&data, 0, sizeof(data));
        if (op == 1) {
            data.values[0] = (tx_len > 0 && tx != NULL && tx[0] != 0) ? 1 : 0;
            if (ioctl(fd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &data) < 0) {
                *out_error = (char *)"hw_xfer: GPIO write ioctl failed";
                return 0;
            }
            return 1;
        }
        if (op == 2) {
            if (ioctl(fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &data) < 0) {
                *out_error = (char *)"hw_xfer: GPIO read ioctl failed";
                return 0;
            }
            unsigned char *dst = (unsigned char *)yaza_rt_v1_alloc(1);
            dst[0] = data.values[0] ? 1U : 0U;
            out_bytes->data = dst;
            out_bytes->length = 1;
            return 1;
        }
        *out_error = (char *)"hw_xfer: invalid GPIO op";
        return 0;
    }
#endif
    *out_error = (char *)"hw_xfer: unsupported hardware kind on this OS";
    return 0;
#endif
}

int32_t yaza_hw_v1_close(int64_t handle) {
    uint32_t idx = 0, gen = 0;
    if (!yaza_hw_v1_unpack_handle(handle, &idx, &gen)) return 0;
    int fd = -1;
    pthread_mutex_lock(&yaza_hw_v1_mutex);
    if (yaza_hw_v1_slots[idx].active && yaza_hw_v1_slots[idx].generation == gen) {
        fd = yaza_hw_v1_slots[idx].fd;
        yaza_hw_v1_slots[idx].fd = -1;
        yaza_hw_v1_slots[idx].active = 0;
        yaza_hw_v1_slots[idx].kind = 0;
    }
    pthread_mutex_unlock(&yaza_hw_v1_mutex);
    if (fd < 0) return 0;
#if defined(_WIN32)
    return 0;
#else
    return close(fd) == 0 ? 1 : 0;
#endif
}
