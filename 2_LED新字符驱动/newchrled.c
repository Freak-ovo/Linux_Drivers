#include <linux/module.h>      /* MODULE_xxx、module_init/module_exit */
#include <linux/kernel.h>      /* printk、pr_info、pr_err */
#include <linux/init.h>        /* __init、__exit */
#include <linux/fs.h>          /* file_operations */
#include <linux/cdev.h>        /* cdev */
#include <linux/device.h>      /* class_create、device_create */
#include <linux/uaccess.h>     /* copy_from_user */
#include <linux/io.h>          /* ioremap、iounmap、readl、writel */


/*==========================================================
 * 1. 字符设备相关定义
 *=========================================================*/

#define NEWCHRLED_NAME     "newchrled"
#define NEWCHRLED_COUNT    1

/*
 * 主设备号：
 * 200：使用固定主设备号
 * 0  ：让内核自动分配主设备号
 */
#define NEWCHRLED_MAJOR    200


/*==========================================================
 * 2. LED 状态
 *=========================================================*/

#define LEDOFF    0
#define LEDON     1


/*==========================================================
 * 3. i.MX6ULL GPIO1_IO03 寄存器物理地址
 *=========================================================*/

/* GPIO1 时钟控制寄存器 */
#define CCM_CCGR1_BASE            0x020C406C

/* GPIO1_IO03 复用寄存器 */
#define SW_MUX_GPIO1_IO03_BASE    0x020E0068

/* GPIO1_IO03 电气属性配置寄存器 */
#define SW_PAD_GPIO1_IO03_BASE    0x020E02F4

/* GPIO1 数据寄存器 */
#define GPIO1_DR_BASE             0x0209C000

/* GPIO1 方向寄存器 */
#define GPIO1_GDIR_BASE           0x0209C004


/*==========================================================
 * 4. ioremap 后得到的内核虚拟地址
 *=========================================================*/

static void __iomem *IMX6U_CCM_CCGR1;
static void __iomem *SW_MUX_GPIO1_IO03;
static void __iomem *SW_PAD_GPIO1_IO03;
static void __iomem *GPIO1_DR;
static void __iomem *GPIO1_GDIR;


/*==========================================================
 * 5. LED 设备结构体
 *=========================================================*/

struct newchrled_dev {

    dev_t devid;            /* 完整设备号 */

    int major;              /* 主设备号 */
    int minor;              /* 次设备号 */

    struct cdev cdev;       /* 字符设备 */

    struct class *class;    /* 设备类 */
    struct device *device;  /* 设备 */
};


/* 定义一个 LED 设备实例 */
static struct newchrled_dev newchrled;


/*==========================================================
 * 6. LED 开关控制
 *=========================================================*/

static void led_switch(unsigned char state)
{
    unsigned int val;

    /*
     * 开发板 LED 通常为低电平点亮：
     *
     * GPIO = 0  -> LED ON
     * GPIO = 1  -> LED OFF
     */

    val = readl(GPIO1_DR);

    if (state == LEDON) {

        /* GPIO1_IO03 输出低电平 */
        val &= ~(1 << 3);

        writel(val, GPIO1_DR);

    } else {

        /* GPIO1_IO03 输出高电平 */
        val |= (1 << 3);

        writel(val, GPIO1_DR);
    }
}


/*==========================================================
 * 7. 打开设备
 *=========================================================*/

static int led_open(struct inode *inode, struct file *filp)
{
    /*
     * 把设备结构体保存到 file 的 private_data 中。
     * 后续 read/write 可以通过 filp 获取设备信息。
     */
    filp->private_data = &newchrled;

    return 0;
}


/*==========================================================
 * 8. 关闭设备
 *=========================================================*/

static int led_release(struct inode *inode, struct file *filp)
{
    struct newchrled_dev *dev = (struct newchrled_dev *)filp->private_data;
    dev = dev; /* 避免编译器警告 */
    return 0;
}


/*==========================================================
 * 9. APP 写设备
 *=========================================================*/

static ssize_t led_write(struct file *filp,
                         const char __user *buf,
                         size_t count,
                         loff_t *f_pos)
{
    unsigned char state;

    /*
     * APP 至少需要传入一个字节。
     */
    if (count < 1)
        return -EINVAL;

    /*
     * buf 是用户空间地址，不能直接访问。
     *
     * 用户空间
     *      ↓
     * copy_from_user()
     *      ↓
     * 内核空间
     */
    if (copy_from_user(&state, buf, 1))
        return -EFAULT;

    /*
     * 检查 APP 传入的数据。
     */
    if (state != LEDON && state != LEDOFF)
        return -EINVAL;

    /*
     * 控制 LED。
     */
    led_switch(state);

    /*
     * write 成功后返回写入的字节数。
     */
    return count;
}


/*==========================================================
 * 10. file_operations
 *=========================================================*/

static const struct file_operations newchrled_fops = {

    .owner   = THIS_MODULE,

    .open    = led_open,

    .release = led_release,

    .write   = led_write,
};


/*==========================================================
 * 11. 初始化 GPIO
 *=========================================================*/

static int led_gpio_init(void)
{
    unsigned int val;


    /*----------------------------------------------
     * 1. 物理地址映射成内核虚拟地址
     *---------------------------------------------*/

    IMX6U_CCM_CCGR1 =
        ioremap(CCM_CCGR1_BASE, 4);

    SW_MUX_GPIO1_IO03 =
        ioremap(SW_MUX_GPIO1_IO03_BASE, 4);

    SW_PAD_GPIO1_IO03 =
        ioremap(SW_PAD_GPIO1_IO03_BASE, 4);

    GPIO1_DR =
        ioremap(GPIO1_DR_BASE, 4);

    GPIO1_GDIR =
        ioremap(GPIO1_GDIR_BASE, 4);


    /*
     * 检查映射是否成功。
     */
    if (!IMX6U_CCM_CCGR1 ||
        !SW_MUX_GPIO1_IO03 ||
        !SW_PAD_GPIO1_IO03 ||
        !GPIO1_DR ||
        !GPIO1_GDIR) {

        pr_err("newchrled: ioremap failed\n");

        return -ENOMEM;
    }


    /*----------------------------------------------
     * 2. 打开 GPIO1 时钟
     *
     * CCGR1 bit26~27 = 11
     *---------------------------------------------*/

    val = readl(IMX6U_CCM_CCGR1);

    val &= ~(3 << 26);
    val |=  (3 << 26);

    writel(val, IMX6U_CCM_CCGR1);


    /*----------------------------------------------
     * 3. GPIO1_IO03 配置为 GPIO 功能
     *
     * ALT5 = GPIO1_IO03
     *---------------------------------------------*/

    writel(5, SW_MUX_GPIO1_IO03);


    /*----------------------------------------------
     * 4. 配置 GPIO1_IO03 电气属性
     *---------------------------------------------*/

    writel(0x10B0, SW_PAD_GPIO1_IO03);


    /*----------------------------------------------
     * 5. GPIO1_IO03 配置为输出
     *
     * GPIO1_GDIR bit3 = 1
     *---------------------------------------------*/

    val = readl(GPIO1_GDIR);

    val |= (1 << 3);

    writel(val, GPIO1_GDIR);


    /*----------------------------------------------
     * 6. 默认关闭 LED
     *---------------------------------------------*/

    led_switch(LEDOFF);


    return 0;
}


/*==========================================================
 * 12. 释放 GPIO 寄存器映射
 *=========================================================*/

static void led_gpio_deinit(void)
{
    /*
     * 卸载驱动前先关闭 LED。
     */
    if (GPIO1_DR)
        led_switch(LEDOFF);


    /*
     * 释放 ioremap 建立的映射。
     */

    if (GPIO1_GDIR)
        iounmap(GPIO1_GDIR);

    if (GPIO1_DR)
        iounmap(GPIO1_DR);

    if (SW_PAD_GPIO1_IO03)
        iounmap(SW_PAD_GPIO1_IO03);

    if (SW_MUX_GPIO1_IO03)
        iounmap(SW_MUX_GPIO1_IO03);

    if (IMX6U_CCM_CCGR1)
        iounmap(IMX6U_CCM_CCGR1);
}


/*==========================================================
 * 13. 驱动入口函数
 *=========================================================*/

static int __init newchrled_init(void)
{
    int ret;


    pr_info("newchrled: init\n");


    /*======================================================
     * 1. 初始化硬件 GPIO
     *=====================================================*/

    ret = led_gpio_init();

    if (ret)
        return ret;


    /*======================================================
     * 2. 申请设备号
     *=====================================================*/

    newchrled.major = NEWCHRLED_MAJOR;
    newchrled.minor = 0;


    /*
     * major != 0
     *
     * 使用指定主设备号。
     */
    if (newchrled.major) {

        newchrled.devid =
            MKDEV(newchrled.major,
                  newchrled.minor);

        ret =
            register_chrdev_region(
                newchrled.devid,
                NEWCHRLED_COUNT,
                NEWCHRLED_NAME);

    } else {

        /*
         * major == 0
         *
         * 让内核自动分配设备号。
         */
        ret =
            alloc_chrdev_region(
                &newchrled.devid,
                0,
                NEWCHRLED_COUNT,
                NEWCHRLED_NAME);

        if (!ret) {

            newchrled.major =
                MAJOR(newchrled.devid);

            newchrled.minor =
                MINOR(newchrled.devid);
        }
    }


    if (ret < 0) {

        pr_err("newchrled: alloc devid failed\n");

        goto fail_devid;
    }


    pr_info("newchrled: major=%d minor=%d\n",
            newchrled.major,
            newchrled.minor);


    /*======================================================
     * 3. 初始化 cdev
     *=====================================================*/

    cdev_init(&newchrled.cdev,
              &newchrled_fops);

    newchrled.cdev.owner =
        THIS_MODULE;


    /*======================================================
     * 4. 将 cdev 添加到内核
     *=====================================================*/

    ret =
        cdev_add(
            &newchrled.cdev,
            newchrled.devid,
            NEWCHRLED_COUNT);

    if (ret < 0) {

        pr_err("newchrled: cdev_add failed\n");

        goto fail_cdev;
    }


    /*======================================================
     * 5. 创建 class
     *=====================================================*/

    newchrled.class =
        class_create(
            THIS_MODULE,
            NEWCHRLED_NAME);

    if (IS_ERR(newchrled.class)) {

        ret =
            PTR_ERR(newchrled.class);

        goto fail_class;
    }


    /*======================================================
     * 6. 自动创建设备节点
     *
     * 最终通常生成：
     *
     * /dev/newchrled
     *=====================================================*/

    newchrled.device =
        device_create(
            newchrled.class,
            NULL,
            newchrled.devid,
            NULL,
            NEWCHRLED_NAME);

    if (IS_ERR(newchrled.device)) {

        ret =
            PTR_ERR(newchrled.device);

        goto fail_device;
    }


    pr_info("newchrled: init success\n");

    return 0;


/*==========================================================
 * 初始化失败后的资源释放
 *=========================================================*/

fail_device:

    class_destroy(newchrled.class);

fail_class:

    cdev_del(&newchrled.cdev);

fail_cdev:

    unregister_chrdev_region(
        newchrled.devid,
        NEWCHRLED_COUNT);

fail_devid:

    led_gpio_deinit();

    return ret;
}


/*==========================================================
 * 14. 驱动退出函数
 *=========================================================*/

static void __exit newchrled_exit(void)
{
    /*
     * 释放顺序基本与初始化相反。
     */


    /* 1. 删除 /dev/newchrled */
    device_destroy(
        newchrled.class,
        newchrled.devid);


    /* 2. 删除 class */
    class_destroy(
        newchrled.class);


    /* 3. 删除字符设备 */
    cdev_del(
        &newchrled.cdev);


    /* 4. 释放设备号 */
    unregister_chrdev_region(
        newchrled.devid,
        NEWCHRLED_COUNT);


    /* 5. 释放 GPIO 寄存器映射 */
    led_gpio_deinit();


    pr_info("newchrled: exit success\n");
}


/*==========================================================
 * 15. 注册模块入口和出口
 *=========================================================*/

module_init(newchrled_init);
module_exit(newchrled_exit);


/*==========================================================
 * 16. 模块信息
 *=========================================================*/

MODULE_LICENSE("GPL");
MODULE_AUTHOR("leo");
MODULE_DESCRIPTION("i.MX6ULL GPIO1_IO03 LED character driver");