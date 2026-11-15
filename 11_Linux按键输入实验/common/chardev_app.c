// SPDX-License-Identifier: GPL-2.0
/*
 * ============================================================================
 * chardev_app.c —— 通用字符设备读写测试程序模板
 * ============================================================================
 *
 * 【用途】
 *   任何“单字节读写”的字符设备都能用这份模板测试：
 *     - 输出类：LED、蜂鸣器、继电器 —— 用 write 0/1
 *     - 输入类：按键、开关           —— 用 read / readloop
 *
 * 【用法】
 *   ./chardev_app <dev> write <0|1>      写一个字节 0 或 1
 *   ./chardev_app <dev> read             读一个字节并打印
 *   ./chardev_app <dev> readloop [n]     循环读 n 次，默认 10 次，每次间隔 1s
 *
 * 【示例】
 *   ./chardev_app /dev/led0   write 1     开灯
 *   ./chardev_app /dev/led0   write 0     关灯
 *   ./chardev_app /dev/key0   read        读一次按键状态
 *   ./chardev_app /dev/key0   readloop 20 轮询 20 次
 *
 * 【修改清单】通常只需要改 usage() 里的示例文字，逻辑不用动。
 * ============================================================================
 */

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

static void usage(const char *prog)
{
    printf("Usage:\n");
    printf("  %s <dev> write <0|1>      写一个字节 0 或 1\n", prog);
    printf("  %s <dev> read             读一个字节并打印\n", prog);
    printf("  %s <dev> readloop [n]     循环读 n 次(默认 10)\n", prog);
    printf("Examples:\n");
    printf("  %s /dev/led0 write 1\n", prog);
    printf("  %s /dev/key0 read\n", prog);
    printf("  %s /dev/key0 readloop 20\n", prog);
}

/* 严格解析单个字符 '0' 或 '1'，避免 atoi 把 "abc" 当 0 */
static int parse_bit(const char *s, int *out)
{
    if (s == NULL || s[0] == '\0' || s[1] != '\0')
        return -1;
    if (s[0] != '0' && s[0] != '1')
        return -1;
    *out = s[0] - '0';
    return 0;
}

/* 写 1 字节，返回 0 成功，-1 失败 */
static int do_write(int fd, int val)
{
    unsigned char buf[1];
    ssize_t ret;

    buf[0] = (unsigned char)val;
    ret = write(fd, buf, sizeof(buf));
    if (ret < 0) {
        printf("write failed: %s\n", strerror(errno));
        return -1;
    }
    if (ret != (ssize_t)sizeof(buf)) {
        printf("write short: %zd/%zu\n", ret, sizeof(buf));
        return -1;
    }
    printf("write ok: %d\n", val);
    return 0;
}

/* 读 1 字节，返回 0 成功，-1 失败 */
static int do_read(int fd)
{
    unsigned char buf[1];
    ssize_t ret;

    ret = read(fd, buf, sizeof(buf));
    if (ret < 0) {
        printf("read failed: %s\n", strerror(errno));
        return -1;
    }
    if (ret == 0) {
        printf("read: EOF\n");
        return -1;
    }
    printf("read: '%c' (0x%02x, %d)\n", buf[0], buf[0], buf[0]);
    return 0;
}

int main(int argc, char *argv[])
{
    const char *dev;
    const char *op;
    int fd = -1;
    int ret = -1;

    if (argc < 3) {
        usage(argv[0]);
        return -1;
    }
    dev = argv[1];
    op  = argv[2];

    /* ---------------- write ---------------- */
    if (strcmp(op, "write") == 0) {
        int val;

        if (argc != 4 || parse_bit(argv[3], &val) != 0) {
            printf("write needs 0 or 1\n");
            usage(argv[0]);
            return -1;
        }

        fd = open(dev, O_WRONLY);
        if (fd < 0) {
            printf("open %s failed: %s\n", dev, strerror(errno));
            return -1;
        }
        ret = do_write(fd, val);
        close(fd);
    }
    /* ---------------- read ---------------- */
    else if (strcmp(op, "read") == 0) {
        if (argc != 3) {
            usage(argv[0]);
            return -1;
        }

        fd = open(dev, O_RDONLY);
        if (fd < 0) {
            printf("open %s failed: %s\n", dev, strerror(errno));
            return -1;
        }
        ret = do_read(fd);
        close(fd);
    }
    /* ---------------- readloop ---------------- */
    else if (strcmp(op, "readloop") == 0) {
        int n = 10;
        int i;

        if (argc == 4)
            n = atoi(argv[3]);
        if (n <= 0)
            n = 10;

        fd = open(dev, O_RDONLY);
        if (fd < 0) {
            printf("open %s failed: %s\n", dev, strerror(errno));
            return -1;
        }
        for (i = 0; i < n; i++) {
            ret = do_read(fd);
            if (ret < 0)
                break;
            sleep(1);
        }
        close(fd);
    }
    /* ---------------- 其他 ---------------- */
    else {
        usage(argv[0]);
        return -1;
    }

    return ret;
}