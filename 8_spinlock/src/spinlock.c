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
 * 关键知识点：
 * 1. struct gpioled_dev gpioled_dev;     // 结构体变量，访问成员用 '.'
 *    gpioled_dev.dev_status = 0;
 *    gpioled_dev.lock;
 *
 * 2. struct gpioled_dev *p = &gpioled_dev; // 结构体指针，访问成员用 '->'
 *    p->dev_status = 0;
 *    p->lock;
 *
 * 3. p->member 等价于 (*p).member。
 *    如果左边是变量，就用 '.'；如果左边是指针，就用 '->'。
 *
 * 4. spin_lock_init(&gpioled_dev.lock);   // 初始化自旋锁
 *    spin_lock(&gpioled_dev.lock);        // 加锁
 *    spin_unlock(&gpioled_dev.lock);      // 解锁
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
#include <linux/spinlock.h>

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
    
    int dev_status;             /* 0表示设备可以使用，1表示设备不能使用 */
    spinlock_t lock;
};

/* 全局设备实例（注意：是结构体变量，不是指针） */
static struct gpioled_dev gpioled_dev;

/**
 * led_open - 打开LED设备
 * @inode:  inode 指针
 * @filp:   文件指针
 *
 * 将全局设备结构体指针保存到 filp->private_data，
 * read/write/release 等函数后续可通过 filp 取回设备对象。
 *
 * 并发控制：同一时刻只允许单个进程打开该设备。
 * 使用自旋锁 + 状态标记 dev_status 保护打开流程：
 *   1. spin_lock_irqsave：上锁并保存当前中断标志，防止中断上下文并发访问；
 *   2. 判断 dev_status，非0代表设备已经被占用；
 *   3. 未占用则 dev_status 加1标记设备占用；
 *   4. spin_unlock_irqrestore：解锁并恢复中断标志。
 *
 * 为什么这里不使用 atomic_dec_and_test？
 *   本例采用自旋锁保护临界区，串行化状态检查与状态修改，
 *   保证“读状态 + 置占用”是原子的，避免先读后改产生竞态；
 *   如果分开 atomic_read + atomic_dec，两次原子操作之间可被调度，
 *   多个进程同时读到空闲，重复打开设备，引发并发bug。
 *
 * 返回值：
 *   0：打开成功
 *   -EBUSY：设备已被占用
 */
static int led_open(struct inode *inode, struct file *filp)
{
    unsigned long irqflag;
    filp->private_data = &gpioled_dev;

    spin_lock_irqsave(&gpioled_dev.lock, irqflag);
    if (gpioled_dev.dev_status) {
        /* 设备已被其他进程打开，忙 */
        spin_unlock_irqrestore(&gpioled_dev.lock, irqflag);
        return -EBUSY;
    }
    gpioled_dev.dev_status++;   /* 标记设备为占用状态 */
    spin_unlock_irqrestore(&gpioled_dev.lock, irqflag);

    return 0;
}

/**
 * led_release - 关闭、释放LED设备
 * @inode:  inode 指针
 * @filp:   文件指针
 *
 * 和 led_open 配对，释放设备占用标记，使设备可以被其他进程再次打开。
 * filp->private_data 中存放着设备结构体指针，由此拿到 dev。
 *
 * 并发保护：使用 spin_lock_irqsave / spin_unlock_irqrestore 保护 dev_status 修改，
 * 关闭中断，避免中断上下文与进程上下文并发访问状态变量。
 *
 * 内核规则：只有 open 成功返回之后，release 才会被调用；
 * 但这里依然做 dev_status 判断，防止异常路径下重复减计数。
 * 将 dev_status 减1，清除占用标记。
 *
 * 返回值：固定返回0
 */
static int led_release(struct inode *inode, struct file *filp)
{
    unsigned long irqflag;
    struct gpioled_dev *dev = filp->private_data;

    spin_lock_irqsave(&dev->lock, irqflag);

    if (dev->dev_status) {
        dev->dev_status--;  /* 清除设备占用标记，设备恢复空闲 */
    }

    spin_unlock_irqrestore(&dev->lock, irqflag);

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

    /* 初始化自旋锁 */
    spin_lock_init(&gpioled_dev.lock);
    gpioled_dev.dev_status = 0;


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