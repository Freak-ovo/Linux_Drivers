// SPDX-License-Identifier: GPL-2.0
/*
 * ============================================================================
 * i.MX6ULL Beep (蜂鸣器) 字符设备驱动
 * ============================================================================
 * 功能：
 * 1. 自动分配设备号，生成 /dev/beep 设备节点
 * 2. 通过设备树获取 GPIO 引脚
 * 3. 提供 open, read, write, release 接口供应用层操作
 * 
 * 设备树节点示例：
 *   beep {
 *       compatible = "alientek,beep";
 *       beep-gpio = <&gpio5 1 GPIO_ACTIVE_LOW>;
 *       status = "okay";
 *   };
 * ============================================================================
 */

#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/ide.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/gpio.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_gpio.h>
#include <linux/uaccess.h>

#define BEEP_CNT        1
#define BEEP_NAME       "beep"

/* 设备结构体 */
struct beep_dev {
    dev_t devid;                /* 设备号 */
    int major;                  /* 主设备号 */
    int minor;                  /* 次设备号 */
    struct cdev cdev;           /* 字符设备 */
    struct class *class;        /* 类 */
    struct device *device;      /* 设备 */
    struct device_node *nd;     /* 设备树节点 */
    int beep_gpio;              /* 使用的 GPIO 编号 */
};

/* 全局设备实例 */
static struct beep_dev g_beep;

/*
 * @description  : 打开设备
 * @param - inode: 传递给驱动的 inode
 * @param - filp : 设备文件，file 结构体有个叫做 private_data 的成员变量
 *                 一般在 open 的时候将 private_data 指向设备结构体。
 * @return       : 0 成功;其他 失败
 */
static int beep_open(struct inode *inode, struct file *filp)
{
    filp->private_data = &g_beep; /* 设置私有数据 */
    return 0;
}

/*
 * @description  : 从设备读取数据（读取当前蜂鸣器状态）
 * @param - filp : 要打开的设备文件(文件描述符)
 * @param - buf  : 返回给用户空间的数据缓冲区
 * @param - cnt  : 要读取的数据长度
 * @param - offt : 相对于文件首地址的偏移
 * @return       : 读取的字节数，若为负值表示读取失败
 */
static ssize_t beep_read(struct file *filp, char __user *buf, size_t cnt, loff_t *offt)
{
    char val;
    
    if (cnt != 1)
        return -EINVAL;

    /* 获取物理引脚电平（因为配置了低电平有效，物理0代表开，物理1代表关） */
    val = gpio_get_value(g_beep.beep_gpio);

    if (copy_to_user(buf, &val, 1)) {
        return -EFAULT;
    }

    return 1;
}

/*
 * @description  : 向设备写数据（控制蜂鸣器响/停）
 * @param - filp : 设备文件，表示打开的文件描述符
 * @param - buf  : 要写给设备写入的数据
 * @param - cnt  : 要写入的数据长度
 * @param - offt : 相对于文件首地址的偏移
 * @return       : 写入的字节数，若为负值表示写入失败
 */
static ssize_t beep_write(struct file *filp, const char __user *buf, size_t cnt, loff_t *offt)
{
    char val;

    if (cnt != 1)
        return -EINVAL;

    if (copy_from_user(&val, buf, 1)) {
        return -EFAULT;
    }

    /* 逻辑修复：应用层传 '1'（ASCII 49）或 1 表示响，'0'（ASCII 48）或 0 表示停 */
    if (val == '1' || val == 1) {
        gpio_set_value(g_beep.beep_gpio, 0); /* 低电平点亮/响 */
    } else if (val == '0' || val == 0) {
        gpio_set_value(g_beep.beep_gpio, 1); /* 高电平熄灭/停 */
    } else {
        return -EINVAL; /* 无效参数 */
    }

    return 1;
}

/*
 * @description  : 关闭/释放设备
 * @param - filp : 要关闭的设备文件(文件描述符)
 * @return       : 0 成功;其他 失败
 */
static int beep_release(struct inode *inode, struct file *filp)
{
    return 0;
}

/* 设备操作函数结构体 */
static const struct file_operations beep_fops = {
    .owner   = THIS_MODULE,
    .open    = beep_open,
    .read    = beep_read,
    .write   = beep_write,
    .release = beep_release,
};

/*
 * @description  : 驱动入口函数
 * @return       : 0 成功;其他 失败
 */
static int __init beep_init(void)
{
    int ret = 0;

    /* 1. 分配字符设备号 */
    ret = alloc_chrdev_region(&g_beep.devid, 0, BEEP_CNT, BEEP_NAME);
    if (ret < 0) {
        pr_err("beep: alloc_chrdev_region failed, ret = %d\n", ret);
        return ret;
    }
    g_beep.major = MAJOR(g_beep.devid);
    g_beep.minor = MINOR(g_beep.devid);
    pr_info("beep: major = %d, minor = %d\n", g_beep.major, g_beep.minor);

    /* 2. 初始化 cdev */
    g_beep.cdev.owner = THIS_MODULE;
    cdev_init(&g_beep.cdev, &beep_fops);

    /* 3. 添加 cdev */
    ret = cdev_add(&g_beep.cdev, g_beep.devid, BEEP_CNT);
    if (ret) {
        pr_err("beep: cdev_add failed, ret = %d\n", ret);
        goto err_cdev_add;
    }

    /* 4. 创建类 */
    g_beep.class = class_create(THIS_MODULE, BEEP_NAME);
    if (IS_ERR(g_beep.class)) {
        ret = PTR_ERR(g_beep.class);
        pr_err("beep: class_create failed\n");
        goto err_class;
    }

    /* 5. 创建设备 (/dev/beep) */
    g_beep.device = device_create(g_beep.class, NULL, g_beep.devid, NULL, BEEP_NAME);
    if (IS_ERR(g_beep.device)) {
        ret = PTR_ERR(g_beep.device);
        pr_err("beep: device_create failed\n");
        goto err_device;
    }

    /* 6. 查找设备树节点 (使用 compatible 属性匹配，比路径匹配更健壮) */
    g_beep.nd = of_find_compatible_node(NULL, NULL, "alientek,beep");
    if (!g_beep.nd) {
        pr_err("beep: device node not found!\n");
        ret = -ENODEV;
        goto err_node;
    }

    /* 7. 获取 GPIO 编号 */
    g_beep.beep_gpio = of_get_named_gpio(g_beep.nd, "beep-gpio", 0);
    if (g_beep.beep_gpio < 0) {
        pr_err("beep: of_get_named_gpio failed, ret = %d\n", g_beep.beep_gpio);
        ret = g_beep.beep_gpio;
        goto err_node;
    }

    /* 8. 申请 GPIO */
    ret = gpio_request(g_beep.beep_gpio, "beep-gpio");
    if (ret) {
        pr_err("beep: gpio_request failed, ret = %d\n", ret);
        goto err_node;
    }

    /* 9. 设置 GPIO 为输出，默认高电平（因为低电平有效，高电平即关灯） */
    ret = gpio_direction_output(g_beep.beep_gpio, 1);
    if (ret) {
        pr_err("beep: gpio_direction_output failed, ret = %d\n", ret);
        goto err_gpio;
    }

    pr_info("beep: driver initialized successfully!\n");
    return 0;

/* 错误处理路径（严格按申请资源的逆序释放） */
err_gpio:
    gpio_free(g_beep.beep_gpio);
err_node:
    device_destroy(g_beep.class, g_beep.devid);
err_device:
    class_destroy(g_beep.class);
err_class:
    cdev_del(&g_beep.cdev);
err_cdev_add:
    unregister_chrdev_region(g_beep.devid, BEEP_CNT);
    return ret;
}

/*
 * @description  : 驱动出口函数
 */
static void __exit beep_exit(void)
{
    /* 关灯保护 */
    gpio_set_value(g_beep.beep_gpio, 1);

    /* 释放 GPIO */
    gpio_free(g_beep.beep_gpio);

    /* 注销字符设备 */
    cdev_del(&g_beep.cdev);
    unregister_chrdev_region(g_beep.devid, BEEP_CNT);

    /* 销毁设备和类 */
    device_destroy(g_beep.class, g_beep.devid);
    class_destroy(g_beep.class);

    pr_info("beep: driver exited!\n");
}

/* 模块入口/出口注册 */
module_init(beep_init);
module_exit(beep_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("leo");
MODULE_DESCRIPTION("i.MX6ULL GPIO beep character device driver");