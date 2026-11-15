/*
 * atomica.c  ——  LED 字符设备控制应用程序
 *
 * 编译（交叉/本地均可）：
 *     gcc latomica.c -o atomica
 * 运行：
 *     ./atomica /dev/gpioled 1     // 开灯
 *     ./atomica /dev/gpioled 0     // 关灯
 *
 * 说明：本程序是用户态 APP，通过 /dev/gpioled 这个设备文件
 *       与内核中的 LED 字符驱动交互。用户态不关心 GPIO
 *       寄存器，只做 open/write/close 三个系统调用，
 *       这正是 Linux "一切皆文件" 的体现。
 */

#include <fcntl.h>      /* open()、O_RDWR */
#include <stdio.h>      /* printf()      */
#include <unistd.h>     /* write()、close() */
#include <stdlib.h>     /* atoi()、exit()   */
#include <string.h>     /* strerror()       */
#include <errno.h>      /* errno            */

#define LEDON   1
#define LEDOFF  0

int main(int argc, char *argv[])
{
    /* ---------- 变量定义 ---------- */
    int fd  = -1;               /* 文件描述符，初值 -1 避免野值 */
    int ret = -1;               /* 系统调用返回值               */
    char *filename = NULL;      /* 设备文件路径                 */
    unsigned char databuf[1];   /* 向驱动写入的数据（1 字节）   */
    int cnt = 0;
    /* ---------- 1. 参数检查 ---------- */
    if (argc != 3) {
        printf("Usage: %s <dev_file> <0|1>\n", argv[0]);
        printf("    0 : LED OFF\n");
        printf("    1 : LED ON \n");
        return -1;
    }
    filename = argv[1];

    /* atoi 不做输入校验，这里手动判断，只允许 0 或 1 */
    databuf[0] = (unsigned char)atoi(argv[2]);
    if (databuf[0] != LEDON && databuf[0] != LEDOFF) {
        printf("Invalid arg '%s', only 0 or 1 allowed.\n", argv[2]);
        return -1;
    }

    /* ---------- 2. 打开设备文件 ---------- */
    /*
     * O_RDWR：以读写方式打开。字符设备驱动在 open() 里通常
     *          会做容器初始化（申请 GPIO、注册 class 等）。
     * 打开失败一般是：
     *   ENOENT  设备节点不存在      —— 检查 mknod / devtmpfs
     *   ENODEV  主次设备号没匹配     —— 检查 register_chrdev
     *   EACCES  权限不足             —— sudo 或加 udev 规则
     *   EBUSY   设备已被占用         —— 另一个进程还开着
     */
    fd = open(filename, O_RDWR);
    if (fd < 0) {
        printf("open %s failed: %s\n", filename, strerror(errno));
        return -1;
    }

    /* ---------- 3. 向驱动写入控制字 ---------- */
    /*
     * write() 会触发驱动 file_operations->write 回调，
     * 驱动里根据 databuf[0] == 1 / 0 去操作 GPIO 寄存器。
     * 这里用 sizeof(databuf) 而不是硬编码 1，
     * 因为 databuf 是数组，sizeof 得到的是数组总字节数（安全）。
     */
    ret = write(fd, databuf, sizeof(databuf));
    if (ret < 0) {
        printf("write failed: %s\n", strerror(errno));
        close(fd);              /* 错误路径也要关，避免 fd 泄漏 */
        return -1;
    }
    /* 模拟应用占用驱动25s */
    while (1) {
        sleep(5);
        cnt++;
        printf("APP running time: %d\r\n", cnt);
        break;
    }
    printf("APP running finished!\r\n");
    /* ---------- 4. 关闭设备 ---------- */
    /*
     * close() 触发驱动 release 回调，驱动里应释放 open 时
     * 申请的资源（GPIO、内存、中断等），否则 rmmod 会失败。
     */
    close(fd);
    return 0;
}