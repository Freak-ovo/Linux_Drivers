/*
 * ============================================================================
 * i.MX6ULL GPIO 按键字符设备驱动
 * ============================================================================
 *
 * 设备节点：/dev/key
 *
 * 功能：
 *   open  /dev/key  -> key_open
 *   read  /dev/key  -> key_read，读取 1 字节
 *                      1：按键按下
 *                      0：按键松开
 *   close /dev/key  -> key_release
 *
 * 说明：
 *   1. 本驱动是“字符设备 + 应用层轮询读取”的按键驱动。
 *   2. 不做中断、消抖、阻塞唤醒；如果需要这些功能，可在此基础上
 *      加定时器/工作队列/input 子系统。
 *   3. 设备树中 key-gpio 如果带 GPIO_ACTIVE_LOW，则 read 返回值会自动
 *      转换为逻辑状态：按下为 1，松开为 0。
 *
 * 设备树节点示例：
 *   / {
 *       key {
 *           compatible = "my,key";
 *           key-gpio = <&gpio1 18 GPIO_ACTIVE_LOW>;
 *           status = "okay";
 *       };
 *   };
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>

#define KEY_CNT         1
#define KEY_NAME        "key"

/*
 * 按键设备结构体
 */
struct key_dev {
    dev_t devid;                /* 设备号 */
    int major;                  /* 主设备号 */
    int minor;                  /* 次设备号 */
    struct cdev cdev;           /* 字符设备 */
    struct class *class;        /* 类 */
    struct device *device;      /* 设备 */
    struct device_node *nd;     /* 设备树节点 */
    int key_gpio;               /* 按键 GPIO 编号 */
    int active_low;             /* 是否低电平有效 */
};

static struct key_dev g_key_dev;

/*
 * key_open - 打开设备
 */
static int key_open(struct inode *inode, struct file *filp)
{
    filp->private_data = &g_key_dev;
    return 0;
}

/*
 * key_release - 关闭设备
 */
static int key_release(struct inode *inode, struct file *filp)
{
    return 0;
}

/*
 * key_read - 读取按键状态
 *
 * 返回值：
 *   成功返回 1，表示读取了 1 字节；
 *   用户缓冲区中：
 *     1：按键按下
 *     0：按键松开
 *
 * 注意：
 *   如果设备树写的是 GPIO_ACTIVE_LOW，
 *   GPIO 实际低电平表示按下，这里会转换成 1。
 */
static ssize_t key_read(struct file *filp,
                        char __user *buf,
                        size_t len,
                        loff_t *off)
{
    struct key_dev *dev = filp->private_data;
    int gpio_val;
    char val;

    if (len < 1)
        return -EINVAL;

    /* 读取 GPIO 原始电平 */
    gpio_val = gpio_get_value(dev->key_gpio);

    /* 如果是低电平有效，则转换为逻辑状态：按下=1，松开=0 */
    if (dev->active_low)
        gpio_val = !gpio_val;

    val = gpio_val ? 1 : 0;

    if (copy_to_user(buf, &val, 1))
        return -EFAULT;

    return 1;
}

/*
 * 文件操作集合
 */
static const struct file_operations key_fops = {
    .owner   = THIS_MODULE,
    .open    = key_open,
    .release = key_release,
    .read    = key_read,
};

/*
 * key_init - 驱动入口
 */
static int __init key_init(void)
{
    int ret = 0;
    enum of_gpio_flags flags;

    /* 1. 分配字符设备号 */
    ret = alloc_chrdev_region(&g_key_dev.devid, 0, KEY_CNT, KEY_NAME);
    if (ret < 0) {
        printk(KERN_ERR "key: alloc_chrdev_region failed, ret = %d\n", ret);
        return ret;
    }

    g_key_dev.major = MAJOR(g_key_dev.devid);
    g_key_dev.minor = MINOR(g_key_dev.devid);

    printk(KERN_INFO "key: major = %d, minor = %d\n",
           g_key_dev.major, g_key_dev.minor);

    /* 2. 初始化 cdev 并绑定 file_operations */
    cdev_init(&g_key_dev.cdev, &key_fops);
    g_key_dev.cdev.owner = THIS_MODULE;

    /* 3. 添加 cdev */
    ret = cdev_add(&g_key_dev.cdev, g_key_dev.devid, KEY_CNT);
    if (ret) {
        printk(KERN_ERR "key: cdev_add failed, ret = %d\n", ret);
        goto err_cdev_add;
    }

    /* 4. 创建类 */
    g_key_dev.class = class_create(THIS_MODULE, KEY_NAME);
    if (IS_ERR(g_key_dev.class)) {
        ret = PTR_ERR(g_key_dev.class);
        printk(KERN_ERR "key: class_create failed\n");
        goto err_class_create;
    }

    /* 5. 创建设备，生成 /dev/key */
    g_key_dev.device = device_create(g_key_dev.class, NULL,
                                     g_key_dev.devid, NULL, KEY_NAME);
    if (IS_ERR(g_key_dev.device)) {
        ret = PTR_ERR(g_key_dev.device);
        printk(KERN_ERR "key: device_create failed\n");
        goto err_device_create;
    }

    /* 6. 查找设备树节点 /key */
    g_key_dev.nd = of_find_node_by_path("/key");
    if (!g_key_dev.nd) {
        printk(KERN_ERR "key: /key node not found\n");
        ret = -ENODEV;
        goto err_node;
    }

    /* 7. 从设备树获取 GPIO 编号和有效电平标志 */
    g_key_dev.key_gpio = of_get_named_gpio_flags(g_key_dev.nd,
                                                 "key-gpio", 0, &flags);
    if (g_key_dev.key_gpio < 0) {
        printk(KERN_ERR "key: of_get_named_gpio_flags failed, ret = %d\n",
               g_key_dev.key_gpio);
        ret = g_key_dev.key_gpio;
        goto err_node;
    }

    g_key_dev.active_low = (flags & OF_GPIO_ACTIVE_LOW) ? 1 : 0;

    /* 8. 申请 GPIO */
    ret = gpio_request(g_key_dev.key_gpio, "key-gpio");
    if (ret) {
        printk(KERN_ERR "key: gpio_request %d failed, ret = %d\n",
               g_key_dev.key_gpio, ret);
        goto err_node;
    }

    /* 9. 配置为输入 */
    ret = gpio_direction_input(g_key_dev.key_gpio);
    if (ret) {
        printk(KERN_ERR "key: gpio_direction_input failed, ret = %d\n", ret);
        goto err_gpio_input;
    }

    printk(KERN_INFO "key: driver loaded successfully\n");
    return 0;

/*
 * 错误处理：按申请顺序逆序释放
 */
err_gpio_input:
    gpio_free(g_key_dev.key_gpio);
err_node:
    device_destroy(g_key_dev.class, g_key_dev.devid);
err_device_create:
    class_destroy(g_key_dev.class);
err_class_create:
    cdev_del(&g_key_dev.cdev);
err_cdev_add:
    unregister_chrdev_region(g_key_dev.devid, KEY_CNT);
    return ret;
}

/*
 * key_exit - 驱动出口
 */
static void __exit key_exit(void)
{
    gpio_free(g_key_dev.key_gpio);

    device_destroy(g_key_dev.class, g_key_dev.devid);
    class_destroy(g_key_dev.class);
    cdev_del(&g_key_dev.cdev);
    unregister_chrdev_region(g_key_dev.devid, KEY_CNT);

    printk(KERN_INFO "key: driver unloaded\n");
}

module_init(key_init);
module_exit(key_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("leo");
MODULE_DESCRIPTION("i.MX6ULL GPIO key character device driver");