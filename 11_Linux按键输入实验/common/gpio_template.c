// SPDX-License-Identifier: GPL-2.0
/*
 * ============================================================================
 * i.MX6ULL 通用 GPIO 字符设备驱动模板
 * ============================================================================
 *
 * 【用途】
 *   任何“单 GPIO + 字符设备”的场景都可以直接复制本文件使用：
 *     - 输出类：LED、蜂鸣器、继电器、三极管使能脚、舵机使能……
 *     - 输入类：按键、拨码开关、限位开关、霍尔传感器……
 *
 * 【修改清单】全局搜索 “[MODIFY]” 即可定位，通常只改这几处：
 *   [MODIFY-1] MYGPIO_NAME        设备名，决定 /dev/xxxN 和 class 名
 *   [MODIFY-2] MYGPIO_IS_OUTPUT   方向：1=输出，0=输入
 *   [MODIFY-3] MYGPIO_OUTPUT_INIT 输出模式初始逻辑电平：0 或 1
 *   [MODIFY-4] mygpio_of_match    设备树 compatible 字符串
 *   [MODIFY-5] (可选) read/write  特殊业务逻辑，一般不用改
 *
 * 【设备树示例 - 输出模式（如 LED / 蜂鸣器）】
 *   / {
 *       myled {
 *           compatible = "alientek,mygpio";
 *           pinctrl-names = "default";
 *           pinctrl-0 = <&pinctrl_myled>;
 *           mygpio-gpios = <&gpio1 3 GPIO_ACTIVE_LOW>;
 *       };
 *   };
 *
 * 【设备树示例 - 输入模式（如按键）】
 *   / {
 *       mykey {
 *           compatible = "alientek,mygpio";
 *           pinctrl-names = "default";
 *           pinctrl-0 = <&pinctrl_mykey>;
 *           mygpio-gpios = <&gpio1 18 GPIO_ACTIVE_LOW>;
 *       };
 *   };
 *
 *   关键规则：
 *     devm_gpiod_get(dev, "mygpio", ...) 里的 "mygpio" 必须与 dts 中
 *     “mygpio-gpios”属性去掉 “-gpios” 后缀后一致，否则取不到 GPIO。
 *
 *   GPIO_ACTIVE_LOW / GPIO_ACTIVE_HIGH 由 gpiod 自动处理：
 *     驱动里只管“逻辑 1 / 逻辑 0”，硬件高/低电平极性不用关心。
 *
 * 【用户空间测试】
 *   输出模式：
 *     echo -n 1 > /dev/mygpio0     # 逻辑 1（如低有效 LED：点亮）
 *     echo -n 0 > /dev/mygpio0     # 逻辑 0（如低有效 LED：熄灭）
 *   输入模式：
 *     cat /dev/mygpio0             # 输出字符 '1' 或 '0'
 *
 * 【设计要点】
 *   - platform driver + of_match_table：设备树匹配、支持多实例
 *   - gpiod API：自动处理 ACTIVE_LOW/HIGH
 *   - devm_* 托管：probe 失败/remove 时自动释放，无需手动 free
 *   - ida 动态 minor：同一驱动可挂多个设备（/dev/mygpio0、1、2…）
 *   - mutex 串行化：多进程同时读写同一 GPIO 不打架
 *   - 版本兼容：class_create、ida、platform_driver.remove 的差异已处理
 */

#include <linux/version.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/gpio/consumer.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/idr.h>
#include <linux/uaccess.h>
#include <linux/errno.h>

/* ==========================================================================
 * [MODIFY] 用户可改的宏
 * ========================================================================== */

/* [MODIFY-1] 设备名：决定 class 名、/dev/<NAME><minor> 节点名 */
#define MYGPIO_NAME         "mygpio"

/* 同一驱动最多支持几个设备实例（多路 LED / 按键可共用一份驱动） */
#define MYGPIO_MAX_MINORS   4

/* [MODIFY-2] 方向：1=输出，0=输入 */
#define MYGPIO_IS_OUTPUT    1

/* [MODIFY-3] 输出模式初始逻辑电平：0 或 1（仅输出模式有效） */
#define MYGPIO_OUTPUT_INIT  0

/*
 * dts 中 GPIO 属性名是 “<con_id>-gpios”，这里 con_id 与之一致。
 * 例如 dts 写 mygpio-gpios，这里就是 "mygpio"。
 */
#define MYGPIO_CON_ID       "mygpio"

/* ==========================================================================
 * 版本兼容宏（一般不需要改）
 * ========================================================================== */

/* ida 接口：4.19 之前用 ida_simple_get/remove，之后用 ida_alloc_max/ida_free */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 19, 0)
#define MYGPIO_IDA_ALLOC(ida, max_minors) \
        ida_alloc_max((ida), (max_minors) - 1, GFP_KERNEL)
#define MYGPIO_IDA_FREE(ida, id)          ida_free((ida), (id))
#else
#define MYGPIO_IDA_ALLOC(ida, max_minors) \
        ida_simple_get((ida), 0, (max_minors), GFP_KERNEL)
#define MYGPIO_IDA_FREE(ida, id)          ida_simple_remove((ida), (id))
#endif

/* ==========================================================================
 * 设备结构体与全局共享资源
 * ========================================================================== */

/* 每个设备实例一份 */
struct mygpio_dev {
    dev_t             devid;        /* 设备号（major 来自全局，minor 动态分配） */
    int               minor;        /* 本实例的 minor，remove 时用于释放 */
    struct cdev       cdev;         /* 字符设备 */
    struct device    *device;       /* /sys/class/mygpio/mygpioN */
    struct gpio_desc *desc;         /* gpiod 句柄，逻辑电平由它翻译 */
    struct mutex      lock;         /* 保护 desc 的并发访问 */
};

/* 全局共享：所有实例共用一段设备号、一个 class、一个 minor 分配器 */
static dev_t         mygpio_dev_base;
static struct class *mygpio_class;
static DEFINE_IDA(mygpio_ida);

/* ==========================================================================
 * file_operations
 * ========================================================================== */

static int mygpio_open(struct inode *inode, struct file *filp)
{
    /* 由 inode->i_cdev 反推实例，天然支持多实例 */
    struct mygpio_dev *dev = container_of(inode->i_cdev, struct mygpio_dev, cdev);

    filp->private_data = dev;
    return 0;
}

/*
 * mygpio_read - 读取 GPIO 当前逻辑电平
 *
 * 返回 1 字节字符：'1' = 逻辑高/有效，'0' = 逻辑低/无效
 * 输入、输出模式都可用（输出模式下可回读当前输出状态）。
 */
static ssize_t mygpio_read(struct file *filp, char __user *buf,
                           size_t cnt, loff_t *offt)
{
    struct mygpio_dev *dev = filp->private_data;
    char val;

    if (cnt < 1)
        return -EINVAL;

    mutex_lock(&dev->lock);
    val = gpiod_get_value(dev->desc) ? '1' : '0';
    mutex_unlock(&dev->lock);

    if (copy_to_user(buf, &val, 1))
        return -EFAULT;

    return 1;
}

/*
 * mygpio_write - 设置 GPIO 逻辑电平（仅输出模式有效）
 *
 * 接受 '1'/1 表示逻辑有效，'0'/0 表示逻辑无效。
 * 输入模式下直接返回 -EPERM，避免误操作把输入脚切成输出。
 */
static ssize_t mygpio_write(struct file *filp, const char __user *buf,
                            size_t cnt, loff_t *offt)
{
    struct mygpio_dev *dev = filp->private_data;
    char val;

#if !MYGPIO_IS_OUTPUT
    return -EPERM;      /* 输入模式不允许写 */
#endif

    if (cnt != 1)
        return -EINVAL;
    if (copy_from_user(&val, buf, 1))
        return -EFAULT;

    mutex_lock(&dev->lock);
    switch (val) {
    case '1':
    case 1:
        gpiod_set_value(dev->desc, 1);   /* 逻辑 1 = 有效电平 */
        break;
    case '0':
    case 0:
        gpiod_set_value(dev->desc, 0);   /* 逻辑 0 = 无效电平 */
        break;
    default:
        mutex_unlock(&dev->lock);
        return -EINVAL;
    }
    mutex_unlock(&dev->lock);

    return 1;
}

static int mygpio_release(struct inode *inode, struct file *filp)
{
    return 0;
}

static const struct file_operations mygpio_fops = {
    .owner   = THIS_MODULE,
    .open    = mygpio_open,
    .read    = mygpio_read,
    .write   = mygpio_write,
    .release = mygpio_release,
};

/* ==========================================================================
 * platform_driver
 * ========================================================================== */

static int mygpio_probe(struct platform_device *pdev)
{
    struct mygpio_dev *dev;
    int ret, minor;

    /* 1. 实例私有结构（devm 托管，remove 时自动释放） */
    dev = devm_kzalloc(&pdev->dev, sizeof(*dev), GFP_KERNEL);
    if (!dev)
        return -ENOMEM;

    mutex_init(&dev->lock);
    platform_set_drvdata(pdev, dev);

    /* 2. 获取 GPIO 描述符（devm 托管，remove 时自动 gpiod_put） */
#if MYGPIO_IS_OUTPUT
    dev->desc = devm_gpiod_get(&pdev->dev, MYGPIO_CON_ID,
                               MYGPIO_OUTPUT_INIT ? GPIOD_OUT_HIGH
                                                  : GPIOD_OUT_LOW);
#else
    dev->desc = devm_gpiod_get(&pdev->dev, MYGPIO_CON_ID, GPIOD_IN);
#endif
    if (IS_ERR(dev->desc)) {
        ret = PTR_ERR(dev->desc);
        dev_err(&pdev->dev, "get gpio '%s' failed: %d\n", MYGPIO_CON_ID, ret);
        return ret;
    }

    /* 3. 动态分配 minor（支持多实例） */
    minor = MYGPIO_IDA_ALLOC(&mygpio_ida, MYGPIO_MAX_MINORS);
    if (minor < 0) {
        dev_err(&pdev->dev, "no free minor: %d\n", minor);
        return minor;
    }
    dev->minor = minor;
    dev->devid = MKDEV(MAJOR(mygpio_dev_base), minor);

    /* 4. 注册 cdev */
    cdev_init(&dev->cdev, &mygpio_fops);
    dev->cdev.owner = THIS_MODULE;
    ret = cdev_add(&dev->cdev, dev->devid, 1);
    if (ret) {
        dev_err(&pdev->dev, "cdev_add failed: %d\n", ret);
        goto err_ida;
    }

    /* 5. 创建设备节点 /dev/mygpioN */
    dev->device = device_create(mygpio_class, &pdev->dev, dev->devid,
                                NULL, "%s%d", MYGPIO_NAME, minor);
    if (IS_ERR(dev->device)) {
        ret = PTR_ERR(dev->device);
        dev_err(&pdev->dev, "device_create failed: %d\n", ret);
        goto err_cdev;
    }

    dev_info(&pdev->dev, "probed: /dev/%s%d major=%d minor=%d\n",
             MYGPIO_NAME, minor, MAJOR(dev->devid), minor);
    return 0;

err_cdev:
    cdev_del(&dev->cdev);
err_ida:
    MYGPIO_IDA_FREE(&mygpio_ida, minor);
    return ret;
}

/*
 * 注意：Linux 6.11 起 platform_driver.remove 返回 void。
 * 若你用的是 6.11+ 内核，把下面的 int 改成 void，并去掉 return 0;。
 */
static int mygpio_remove(struct platform_device *pdev)
{
    struct mygpio_dev *dev = platform_get_drvdata(pdev);

#if MYGPIO_IS_OUTPUT
    /* 卸载前恢复到无效电平，避免 LED/蜂鸣器卸不掉 */
    gpiod_set_value(dev->desc, 0);
#endif

    device_destroy(mygpio_class, dev->devid);
    cdev_del(&dev->cdev);
    MYGPIO_IDA_FREE(&mygpio_ida, dev->minor);
    mutex_destroy(&dev->lock);
    /* dev 与 desc 由 devm 自动释放 */
    return 0;
}

/* [MODIFY-4] 设备树 compatible，必须与 dts 里一致 */
static const struct of_device_id mygpio_of_match[] = {
    { .compatible = "alientek,mygpio" },
    { /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, mygpio_of_match);

static struct platform_driver mygpio_driver = {
    .probe  = mygpio_probe,
    .remove = mygpio_remove,
    .driver = {
        .name           = "imx6ull-mygpio",
        .of_match_table = mygpio_of_match,
    },
};

/* ==========================================================================
 * module init / exit
 * ========================================================================== */

static int __init mygpio_init(void)
{
    int ret;

    /* 一次性拿一段设备号区间，供所有实例共用 */
    ret = alloc_chrdev_region(&mygpio_dev_base, 0, MYGPIO_MAX_MINORS,
                              MYGPIO_NAME);
    if (ret)
        return ret;

    /* class_create 接口：Linux 6.4 起只剩一个参数 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    mygpio_class = class_create(MYGPIO_NAME);
#else
    mygpio_class = class_create(THIS_MODULE, MYGPIO_NAME);
#endif
    if (IS_ERR(mygpio_class)) {
        ret = PTR_ERR(mygpio_class);
        goto err_chrdev;
    }

    ret = platform_driver_register(&mygpio_driver);
    if (ret) {
        pr_err("mygpio: platform_driver_register failed: %d\n", ret);
        goto err_class;
    }
    return 0;

err_class:
    class_destroy(mygpio_class);
err_chrdev:
    unregister_chrdev_region(mygpio_dev_base, MYGPIO_MAX_MINORS);
    return ret;
}

static void __exit mygpio_exit(void)
{
    platform_driver_unregister(&mygpio_driver);
    class_destroy(mygpio_class);
    unregister_chrdev_region(mygpio_dev_base, MYGPIO_MAX_MINORS);
    ida_destroy(&mygpio_ida);
}

module_init(mygpio_init);
module_exit(mygpio_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("leo");
MODULE_DESCRIPTION("i.MX6ULL generic GPIO char driver template (platform + gpiod)");