#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>

#include <linux/delay.h>    /* 延时函数 */
#include <linux/slab.h>     /* 内存分配函数 */
#include <linux/bitrev.h>   /* 位反转函数 */
#include <linux/mutex.h>    /* 互斥锁函数 */
#include <linux/uaccess.h>  /* 用户空间访问函数 */
#include <linux/io.h>   /* 输入输出函数 */



#define CHARDEVBASE_MAJOR 200   /* 主设备号 */
#define CHARDEVBASE_NAME "chrdevbase"   /* 设备名称 */

static char read_buf[1024] = {0};  /* 读缓冲区 */
static char write_buf[1024] = {0};  /* 写缓冲区 */
int count = 128;  /* 缓冲区大小 */




static int chrdevbase_open(struct inode *inode, struct file *filp){
    printk("chrdevbase_open\r\n");  /* 打开设备时调用的函数 */

    return 0;
}

static int chrdevbase_release(struct inode *inode, struct file *filp){
    printk("chrdevbase_release\r\n");  /* 关闭设备时调用的函数 */

    return 0;
}

static ssize_t chrdevbase_read(struct file *filp, char __user *buf, size_t count, loff_t *ppos){
    printk("chrdevbase_read\r\n");  /* 读取设备时调用的函数 */

    int ret = 0;
    /* 从用户空间读取数据到内核空间缓冲区 */
    ret = copy_to_user(buf, read_buf, count);
    if (ret == 0){
        printk("chrdevbase_read: copy_to_user success, ret = %d\r\n", ret);
    }
    else{
        printk("chrdevbase_read: copy_to_user failed, ret = %d\r\n", ret);
    }

    return ret;
}

static ssize_t chrdevbase_write(struct file *filp, const char __user *buf, size_t count, loff_t *ppos){
    printk("chrdevbase_write\r\n");  /* 写入设备时调用的函数 */
    
    int ret = 0;
    /* 从用户空间读取数据到内核空间缓冲区 */
    ret = copy_from_user(write_buf, buf, count);
    if (ret == 0){
        printk("chrdevbase_write: copy_from_user success, ret = %d\r\n", ret);
    }
    else{
        printk("chrdevbase_write: copy_from_user failed, ret = %d\r\n", ret);
    }
    printk("chrdevbase_write: write_buf = %s\r\n", write_buf);

    return ret;
}

/* 文件操作结构体 */
static struct file_operations chrdevbase_fops={
    .owner = THIS_MODULE,   /* 指向当前模块的指针 */
    .open = chrdevbase_open,     /* 打开设备 */
    .release = chrdevbase_release,   /* 关闭设备 */
    .read = chrdevbase_read,     /* 读取设备 */
    .write = chrdevbase_write,   /* 写入设备 */
};

static int __init chrdevbase_init(void)
{
    int ret = 0;
    printk("chrdevbase_init\r\n");
    /* 注册字符设备 */
/*     int register_chrdev(unsigned int major, char *name, 
                const struct file_operations *fops); */
    ret = register_chrdev(CHARDEVBASE_MAJOR, CHARDEVBASE_NAME, &chrdevbase_fops);
    
    if(ret < 0){
        printk("chrdevbase_init: register_chrdev failed, ret = %d\r\n", ret);
        return ret;
    }
    else{
        printk("chrdevbase_init: register_chrdev success, ret = %d\r\n", ret);
    }
    
    return 0;
}
static void __exit chrdevbase_exit(void)
{
    printk("chrdevbase_exit\r\n");
    /* 注销字符设备 */
/*     int unregister_chrdev(unsigned int major, char *name); */
    unregister_chrdev(CHARDEVBASE_MAJOR, CHARDEVBASE_NAME);
}

/* 
模块入口与出口
 */

module_init(chrdevbase_init); /* 入口 */
module_exit(chrdevbase_exit); /* 出口 */

/* 
模块信息
 */
MODULE_LICENSE("GPL");  /* 许可证 */
MODULE_AUTHOR("leo");  /* 作者 */
MODULE_DESCRIPTION("chrdevbase driver");  /* 描述 */
