/*
 * app.c —— Beep (蜂鸣器) 字符设备控制应用程序
 *
 * 运行：
 *     ./app /dev/beep 1     // 蜂鸣器响
 *     ./app /dev/beep 0     // 蜂鸣器停
 */

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

int main(int argc, char *argv[])
{
    int fd  = -1;
    int ret = -1;
    char *filename = NULL;
    unsigned char databuf[1];

    /* 1. 参数检查 */
    if (argc != 3) {
        printf("Usage: %s <dev_file> <0|1>\n", argv[0]);
        printf("    0 : BEEP OFF\n");
        printf("    1 : BEEP ON \n");
        return -1;
    }
    filename = argv[1];

    /* 优化：直接判断字符串，比 atoi 更安全 */
    if (strcmp(argv[2], "1") == 0) {
        databuf[0] = 1;     /* 传入数值 1 */
    } else if (strcmp(argv[2], "0") == 0) {
        databuf[0] = 0;     /* 传入数值 0 */
    } else {
        printf("Invalid arg '%s', only 0 or 1 allowed.\n", argv[2]);
        return -1;
    }

    /* 2. 打开设备文件 */
    fd = open(filename, O_RDWR);
    if (fd < 0) {
        printf("open %s failed: %s\n", filename, strerror(errno));
        return -1;
    }

    /* 3. 向驱动写入控制字 */
    ret = write(fd, databuf, sizeof(databuf));
    if (ret < 0) {
        printf("write failed: %s\n", strerror(errno));
        close(fd);
        return -1;
    }

    /* 4. 关闭设备 */
    close(fd);
    return 0;
}