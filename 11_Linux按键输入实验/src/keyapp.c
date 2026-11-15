// SPDX-License-Identifier: GPL-2.0
/*
 * ============================================================================
 * keyapp.c —— 按键字符设备测试程序
 * ============================================================================
 *
 * 编译：
 *     arm-linux-gnueabihf-gcc keyapp.c -o keyapp
 *
 * 运行：
 *     ./keyapp /dev/key0                 无限轮询，Ctrl+C 退出
 *     ./keyapp /dev/key0 100             轮询 100 次后退出
 *     ./keyapp /dev/key0 100 200         轮询 100 次，每次间隔 200ms
 *
 * 说明：
 *   key 驱动是“输入型”字符设备：
 *     - open 用 O_RDONLY
 *     - read 返回 1 字节：'1' 表示按下，'0' 表示松开
 *       （同时兼容驱动返回二进制 1/0 的情况）
 *     - write 在输入模式驱动里会返回 -EPERM，本 app 不调用
 *
 *   与 LED 的 atomica.c 的区别：
 *     1. 不写设备，只读设备；
 *     2. 命令行参数不是 0/1，而是“轮询次数 / 间隔毫秒”；
 *     3. 用 Ctrl+C 或次数上限退出，避免死循环；
 *     4. 只在按键状态变化时打印，避免刷屏。
 * ============================================================================
 */

#include <fcntl.h>      /* open()、O_RDONLY */
#include <stdio.h>      /* printf() */
#include <unistd.h>     /* read()、close()、usleep() */
#include <stdlib.h>     /* atoi() */
#include <string.h>     /* strerror() */
#include <errno.h>      /* errno */
#include <signal.h>     /* signal()、SIGINT */

/* Ctrl+C / kill 时置 1，主循环检测到后优雅退出 */
static volatile sig_atomic_t g_stop = 0;

static void sig_handler(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void usage(const char *prog)
{
    printf("Usage: %s <dev> [count] [interval_ms]\n", prog);
    printf("  count        轮询次数，缺省 0 表示无限循环\n");
    printf("  interval_ms  每次间隔毫秒，缺省 200\n");
    printf("Examples:\n");
    printf("  %s /dev/key0\n", prog);
    printf("  %s /dev/key0 100 200\n", prog);
}

int main(int argc, char *argv[])
{
    const char *dev;
    int fd = -1;
    int count = 0;              /* 0 = 无限循环 */
    int interval_ms = 200;
    int i = 0;
    int last = -1;              /* 上一次按键状态，-1 表示未知 */
    int pressed;
    unsigned char buf[1];
    ssize_t ret;

    /* ---------- 1. 参数检查 ---------- */
    if (argc < 2) {
        usage(argv[0]);
        return -1;
    }
    dev = argv[1];
    if (argc >= 3)
        count = atoi(argv[2]);
    if (argc >= 4)
        interval_ms = atoi(argv[3]);
    if (interval_ms <= 0)
        interval_ms = 200;

    /* ---------- 2. 注册退出信号 ---------- */
    signal(SIGINT,  sig_handler);
    signal(SIGTERM, sig_handler);

    /* ---------- 3. 打开设备 ---------- */
    /*
     * key 是只读设备，用 O_RDONLY 语义最清晰。
     * 常见失败原因：
     *   ENOENT   /dev/key0 不存在 —— 驱动没加载或设备节点没生成
     *   ENODEV   主次设备号不匹配 —— 检查 insmod、/proc/devices
     *   EACCES   权限不足         —— sudo 或改 udev 规则
     */
    fd = open(dev, O_RDONLY);
    if (fd < 0) {
        printf("open %s failed: %s\n", dev, strerror(errno));
        return -1;
    }

    printf("start polling %s (count=%d, interval=%dms), Ctrl+C to stop\n",
           dev, count, interval_ms);

    /* ---------- 4. 轮询读取 ---------- */
    while (!g_stop) {
        ret = read(fd, buf, sizeof(buf));
        if (ret < 0) {
            printf("read failed: %s\n", strerror(errno));
            break;
        }
        if (ret == 0) {
            printf("read: EOF\n");
            break;
        }

        /*
         * 兼容两种驱动返回：
         *   字符 '1' / '0'（gpiod 版本模板返回字符）
         *   二进制 1 / 0（早期 key.c 返回 int 截断）
         */
        if (buf[0] == '1' || buf[0] == 1)
            pressed = 1;
        else if (buf[0] == '0' || buf[0] == 0)
            pressed = 0;
        else {
            printf("unknown value: 0x%02x\n", buf[0]);
            pressed = -1;
        }

        /*
         * 只在状态变化时打印，避免轮询刷屏。
         * 如果想每次都打印，把 if (pressed != last) 去掉即可。
         */
        if (pressed >= 0 && pressed != last) {
            printf("key %s\n", pressed ? "pressed" : "released");
            last = pressed;
        }

        i++;
        if (count > 0 && i >= count)
            break;

        usleep(interval_ms * 1000);   /* 毫秒 → 微秒 */
    }

    /* ---------- 5. 关闭设备 ---------- */
    close(fd);
    printf("keyapp exit\n");
    return 0;
}