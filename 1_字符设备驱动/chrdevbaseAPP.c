#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>   /* atoi */
#include <string.h>   /* memset、memcpy */




/* 
 * argc:应用程序参数个数
 * argv:应用程序参数数组
 * chrdevbaseAPP <filename>
 * chrdevbaseAPP:打开设备文件
 * filename:设备文件名
 * ./chrdevbaseAPP /dev/chrdevbase 1 表示从驱动里面读取数据
 * ./chrdevbaseAPP /dev/chrdevbase 2 表示向驱动里面写入数据


 */

int main(int argc, char *argv[])
{
    int ret = 0;
    int fd = 0;
    char *filename;
    filename = argv[1];
    char read_buf[1024] = {0};
    char write_buf[1024] = "hello world";
    static char usrdata[1024] = {"usr data"};
    size_t count = 1024;

    fd = open(filename, O_RDWR);
    if (fd < 0)
    {
        printf("open %s failed\r\n", filename);
        return -1;
    }
    else
    {
        printf("open %s success, fd = %d\r\n", filename, fd);
    }

    /* read */
    /* ssize_t read(int fd, void buf[.count], size_t count); */
    if (atoi(argv[2]) == 1){
        memset(read_buf, 0, count);
        ret = read(fd, read_buf, count);
        if (ret < 0)
        {
            printf("read %s failed\r\n", filename);
            return -1;
        }
        else
        {
            printf("read %s success, ret = %d\r\n", filename, ret);
        }

    }


    /* write */
    if (atoi(argv[2]) == 2){
        memcpy(write_buf, usrdata, sizeof(usrdata));
        ret = write(fd, write_buf, sizeof(usrdata));
        if (ret < 0)
        {
            printf("write %s failed\r\n", filename);
            return -1;
        }
        else
        {
            printf("write %s success, ret = %d\r\n", filename, ret);
        }

    }
    /* 关闭文件 */
    ret = close(fd);
    if (ret < 0)
    {
        printf("close %s failed\r\n", filename);
    }
    else
    {
        printf("close %s success\r\n", filename);
    }
    
    return 0;
}