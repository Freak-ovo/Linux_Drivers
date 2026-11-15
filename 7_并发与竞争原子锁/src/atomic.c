/*
 * ============================================================================
 * 代码逻辑说明
 * ============================================================================
 *
 * 本驱动是一个基于 i.MX6ULL 的 GPIO LED 字符设备驱动，整体流程如下：
 *
 * 1. 驱动加载（led_init）
 *    - 分配字符设备号（自动分配）
 *    - 初始化 cdev，绑定 file_operations
 *    - 添加 cdev 到内核
 *    - 创建 class 和 device，自动生成 /dev/gpioled 设备节点
 *    - 从设备树中查找 /gpioled 节点
 *    - 从设备树属性 "led-gpio" 中获取 GPIO 编号
 *    - 申请该 GPIO，配置为输出模式，默认高电平（灭灯）
 *
 * 2. 应用层操作
 *    - open  /dev/gpioled  → led_open，保存私有数据
 *    - write /dev/gpioled  → led_write，写入 1 点亮，写入 0 熄灭
 *    - read  /dev/gpioled  → led_read，读取当前 GPIO 电平状态
 *    - close /dev/gpioled  → led_release
 *
 * 3. 驱动卸载（led_exit）
 *    - 关灯
 *    - 释放 GPIO
 *    - 销毁 device / class / cdev
 *    - 注销设备号
 *
 * 设备树节点示例：
 *   / {
 *       gpioled {
 *           compatible = "my,gpioled";
 *           led-gpio = <&gpio1 3 GPIO_ACTIVE_LOW>;
 *           status = "okay";
 *       };
 *   };
 *
 * 注意：这里假设 LED 为低电平点亮（GPIO_ACTIVE_LOW），
 *       写 1 时输出低电平点亮，写 0 时输出高电平熄灭。
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/io.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/atomic.h>


/* LED 设备数量和设备名称 */
#define GPIOLED_CNT         1
#define GPIOLED_NAME        "gpioled"

/*
 * 设备结构体：保存该驱动的所有状态信息
 * 包括设备号、cdev、class、device、设备树节点指针、GPIO 编号
 */
struct gpioled_dev {
    dev_t devid;                /* 设备号 */
    int major;                  /* 主设备号 */
    int minor;                  /* 次设备号 */
    struct cdev cdev;           /* 字符设备 */
    struct class *class;        /* 类 */
    struct device *device;      /* 设备 */
    struct device_node *nd;     /* 设备树节点 */
    int led_gpio;               /* LED 所使用的 GPIO 编号 */
    atomic_t lock;              /* 原子变量：1 表示设备可用，0 表示被占用 */
};

/* 全局设备实例（注意：是结构体变量，不是指针） */
static struct gpioled_dev gpioled_dev;

/*
 * led_open - 打开设备
 * @inode:  inode 指针
 * @filp:   文件指针
 *
 * 将全局设备结构体保存到 filp->private_data，
 * 后续 read/write/release 都可以从 filp 中取回。
 *
 * 并发控制：设备只允许一个进程打开。
 *   初始 lock = 1。
 *   atomic_dec_and_test(&lock)：
 *     - 若减前 > 0，减后为 0，返回 true  → 成功占用；
 *     - 若减前 <= 0，减后非 0，返回 false → 已被占用，
 *       需要 atomic_inc 把值补回去（因为 dec 已经执行了），再返回 -EBUSY。
 *
 * 为什么不用 atomic_read + atomic_dec？
 *   这两个操作之间可能被调度打断，两个进程都读到 1，
 *   都判断通过、都 dec，导致设备被重复打开。属于典型竞态。
 */
static int led_open(struct inode *inode, struct file *filp)
{
    filp->private_data = &gpioled_dev;

    /* 原子地“减一并判断”：只有从 1 减到 0 的那次才算成功占用 */
    if (atomic_dec_and_test(&gpioled_dev.lock)) {
        return 0;                       /* 成功占用 */
    } else {
        atomic_inc(&gpioled_dev.lock);  /* 补偿：把刚才减掉的加回来 */
        return -EBUSY;                  /* 设备已被占用 */
    }
}

/*
 * led_release - 关闭/释放设备
 *
 * 与 open 对称：把 lock 加回 1，表示设备重新可用。
 * 注意：只有 open 成功时 release 才会被调用，
 *       所以这里不需要判断 lock 当前值。
 */
static int led_release(struct inode *inode, struct file *filp)
{
    struct gpioled_dev *dev = filp->private_data;

    atomic_inc(&dev->lock);  /* 加一：释放设备 */
    return 0;
}

/*
 * led_read - 读取 LED 当前状态
 * @filp:   文件指针
 * @buf:    用户空间缓冲区
 * @len:    读取长度
 * @off:    文件偏移
 *
 * 返回当前 GPIO 的电平值（0 或 1），写入用户缓冲区。
 */
static ssize_t led_read(struct file *filp,
                        char __user *buf,
                        size_t len, loff_t *off)
{
    int val;

    /* 只支持读取 1 字节 */
    if (len != 1)
        return -EINVAL;

    /* 获取当前 GPIO 电平 */
    val = gpio_get_value(gpioled_dev.led_gpio);

    /* 拷贝到用户空间 */
    if (copy_to_user(buf, &val, 1))
        return -EFAULT;

    return 1;
}

/*
 * led_write - 控制 LED 亮灭
 * @filp:   文件指针
 * @buf:    用户空间缓冲区
 * @len:    写入长度
 * @off:    文件偏移
 *
 * 写入非 0 值点亮 LED，写入 0 熄灭 LED。
 * 由于硬件为低电平点亮（GPIO_ACTIVE_LOW），
 * 所以写 1 时输出低电平，写 0 时输出高电平。
 */
static ssize_t led_write(struct file *filp,
                         const char __user *buf,
                         size_t len, loff_t *off)
{
    char val;

    /* 只支持写入 1 字节 */
    if (len != 1)
        return -EINVAL;

    /* 从用户空间拷贝数据 */
    if (copy_from_user(&val, buf, 1))
        return -EFAULT;

    /* 根据写入值设置 GPIO 电平：写1→低电平点亮，写0→高电平熄灭 */
    gpio_set_value(gpioled_dev.led_gpio, val ? 0 : 1);

    return 1;
}

/*
 * 文件操作集合：将 open/read/write/release 注册到 VFS
 */
static const struct file_operations gpioled_fops = {
    .owner   = THIS_MODULE,
    .open    = led_open,
    .release = led_release,
    .read    = led_read,
    .write   = led_write,
};

/*
 * led_init - 驱动入口函数（insmod 时调用）
 *
 * 执行顺序：
 *   1. 分配字符设备号
 *   2. 初始化 cdev
 *   3. 添加 cdev
 *   4. 创建 class
 *   5. 创建 device（生成 /dev/gpioled）
 *   6. 从设备树获取节点
 *   7. 从设备树获取 GPIO 编号
 *   8. 申请 GPIO
 *   9. 配置 GPIO 为输出，默认高电平（灭灯）
 *
 * 错误处理采用“逐级回退”的 goto 链：
 *   每个标签只做“当前失败点对应的一步清理”，
 *   然后顺序 fall through 到下一个标签，继续清理更早申请的资源。
 */
static int __init led_init(void)
{
    int ret = 0;

    /* 初始化原子变量：1 表示设备可用 */
    atomic_set(&gpioled_dev.lock, 1);

    /* ---- 第一步：分配字符设备号（自动分配） ---- */
    ret = alloc_chrdev_region(&gpioled_dev.devid, 0,
                              GPIOLED_CNT, GPIOLED_NAME);
    if (ret < 0) {
        printk(KERN_ERR "alloc_chrdev_region failed, ret = %d\n", ret);
        return ret;                     /* 没申请到任何资源，直接返回 */
    }
    gpioled_dev.major = MAJOR(gpioled_dev.devid);
    gpioled_dev.minor = MINOR(gpioled_dev.devid);
    printk(KERN_INFO "gpioled: major = %d, minor = %d\n",
           gpioled_dev.major, gpioled_dev.minor);

    /* ---- 第二步：初始化 cdev，绑定 file_operations ---- */
    cdev_init(&gpioled_dev.cdev, &gpioled_fops);
    gpioled_dev.cdev.owner = THIS_MODULE;

    /* ---- 第三步：添加 cdev 到内核 ---- */
    ret = cdev_add(&gpioled_dev.cdev, gpioled_dev.devid, GPIOLED_CNT);
    if (ret) {
        printk(KERN_ERR "cdev_add failed, ret = %d\n", ret);
        goto err_cdev_add;              /* 需注销设备号 */
    }

    /* ---- 第四步：创建类 ---- */
    gpioled_dev.class = class_create(THIS_MODULE, GPIOLED_NAME);
    if (IS_ERR(gpioled_dev.class)) {
        ret = PTR_ERR(gpioled_dev.class);
        printk(KERN_ERR "class_create failed\n");
        goto err_class_create;          /* 需 cdev_del + 注销设备号 */
    }

    /* ---- 第五步：创建设备，自动生成 /dev/gpioled ---- */
    gpioled_dev.device = device_create(gpioled_dev.class, NULL,
                                       gpioled_dev.devid, NULL,
                                       GPIOLED_NAME);
    if (IS_ERR(gpioled_dev.device)) {
        ret = PTR_ERR(gpioled_dev.device);
        printk(KERN_ERR "device_create failed\n");
        goto err_device_create;         /* 需 class_destroy + cdev_del + 注销 */
    }

    /* ---- 第六步：从设备树中查找 /gpioled 节点 ---- */
    gpioled_dev.nd = of_find_node_by_path("/gpioled");
    if (!gpioled_dev.nd) {
        printk(KERN_ERR "gpioled node not found!\n");
        ret = -ENODEV;
        goto err_node;                  /* 需销毁 device/class、cdev、设备号 */
    }

    /* ---- 第七步：从设备树属性 "led-gpio" 获取 GPIO 编号 ---- */
    gpioled_dev.led_gpio = of_get_named_gpio(gpioled_dev.nd, "led-gpio", 0);
    if (gpioled_dev.led_gpio < 0) {
        printk(KERN_ERR "of_get_named_gpio failed, ret = %d\n",
               gpioled_dev.led_gpio);
        ret = gpioled_dev.led_gpio;
        goto err_node;                  /* 同上，节点已查到但没申请 GPIO */
    }

    /* ---- 第八步：申请 GPIO ---- */
    ret = gpio_request(gpioled_dev.led_gpio, "led-gpio");
    if (ret) {
        printk(KERN_ERR "gpio_request failed, ret = %d\n", ret);
        goto err_node;                  /* 还没申请到 GPIO，不需要 gpio_free */
    }

    /* ---- 第九步：配置 GPIO 为输出，默认高电平（灭灯） ---- */
    ret = gpio_direction_output(gpioled_dev.led_gpio, 1);
    if (ret) {
        printk(KERN_ERR "gpio_direction_output failed, ret = %d\n", ret);
        goto err_gpio;                  /* GPIO 已申请，需要 gpio_free */
    }

    printk(KERN_INFO "gpioled: driver loaded successfully\n");
    return 0;

/*
 * ---- 错误处理：按申请顺序逆序逐级释放 ----
 * 进入某个标签后，会顺序往下执行，直到最后的 return。
 * 例如 goto err_gpio 会执行：
 *   gpio_free → device_destroy → class_destroy → cdev_del → unregister
 */
err_gpio:
    gpio_free(gpioled_dev.led_gpio);    /* 第八步申请的资源 */
err_node:
    device_destroy(gpioled_dev.class, gpioled_dev.devid);  /* 第五步 */
err_device_create:
    class_destroy(gpioled_dev.class);   /* 第四步 */
err_class_create:
    cdev_del(&gpioled_dev.cdev);        /* 第三步 */
err_cdev_add:
    unregister_chrdev_region(gpioled_dev.devid, GPIOLED_CNT); /* 第一步 */
    return ret;
}

/*
 * led_exit - 驱动退出函数（rmmod 时调用）
 *
 * 执行顺序与 led_init 相反：
 *   1. 关灯
 *   2. 释放 GPIO
 *   3. 销毁 device
 *   4. 销毁 class
 *   5. 删除 cdev
 *   6. 注销设备号
 */
static void __exit led_exit(void)
{
    /* 关灯：输出高电平熄灭 LED */
    gpio_set_value(gpioled_dev.led_gpio, 1);

    /* 释放 GPIO */
    gpio_free(gpioled_dev.led_gpio);

    /* 销毁设备 */
    device_destroy(gpioled_dev.class, gpioled_dev.devid);

    /* 销毁类 */
    class_destroy(gpioled_dev.class);

    /* 删除 cdev */
    cdev_del(&gpioled_dev.cdev);

    /* 注销设备号 */
    unregister_chrdev_region(gpioled_dev.devid, GPIOLED_CNT);

    printk(KERN_INFO "gpioled: driver unloaded\n");
}

module_init(led_init);
module_exit(led_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("leo");
MODULE_DESCRIPTION("i.MX6ULL GPIO LED character device driver");