#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>   /* atoi */
#include <string.h>   /* memset、memcpy */




/* 
 * argc:应用程序参数个数
 * argv:应用程序参数数组
 * ledAPP <filename>    0 表示打开LED，1 表示关闭LED
 * ledAPP:打开设备文件
 * filename:设备文件名
 * ./ledAPP /dev/led 1 表示从驱动里面读取数据
 * ./ledAPP /dev/led 2 表示向驱动里面写入数据


 */



#define LEDON   1
#define LEDOFF  0
int main(int argc, char *argv[])
{
    int fd ret;
    char *filename;

    unsigned char buf[1];
    if (argc != 3)
    {
        printf("Error Usage!\r\n");
        return -1;
    }
    /* 打开驱动文件 */
    filename = argv[1];
    if (fd < 0)
    {
        printf("file %s open faild!\r\n", filename);
        return -1;

    }
    
    databuf[0] = atoi(argv[2]); /* 将字符转化为数字 */
    ret = write(fd, databuf, sizeof(databuf));
    if (ret < 0)
    {
        printf("LED Control Failed!\r\n");
        close(fd);
        return -1;
    }

    close(fd);
    return 0;
}