/*
 * dtsled.c —— 基于设备树的 IMX6U LED 字符设备驱动
 *
 * 设备树节点示例（/alphaled）：
 *   alphaled {
 *       compatible = "atkalpha-led";
 *       status = "okay";
 *       reg = <0x020C4068 0x04   // CCM_CCGR1
 *              0x020E04B4 0x04   // SW_MUX_GPIO1_IO03
 *              0x020E02E8 0x04   // SW_PAD_GPIO1_IO03
 *              0x0209C000 0x04   // GPIO1_DR
 *              0x0209C004 0x04>; // GPIO1_GDIR
 *   };
 */

#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/gpio.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/io.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <linux/fs.h>          /* struct file / file_operations / register_chrdev_region */
#define DTSLED_CNT      1
#define DTSLED_NAME     "dtsled"

/* 注意：必须是数字，不能是字符串 "0"/"1" */
#define LED_OFF         0
#define LED_ON          1

/* 映射后的寄存器虚拟地址 */
static void __iomem *IMX6U_CCM_CCGR1;
static void __iomem *SW_MUX_GPIO1_IO03;
static void __iomem *SW_PAD_GPIO1_IO03;
static void __iomem *GPIO1_DR;
static void __iomem *GPIO1_GDIR;

struct dtsled_dev {
    dev_t devid;
    struct cdev cdev;
    struct class *class;
    struct device *device;
    int major;
    int minor;
    struct device_node *nd;
};

static struct dtsled_dev dtsled;

/* ---------------- LED 硬件操作 ---------------- */

static void led_switch(u8 status)
{
    u32 value = 0;

    if (status == LED_ON) {                 /* 低电平点亮 */
        value = readl(GPIO1_DR);
        value &= ~(1 << 3);
        writel(value, GPIO1_DR);
    } else if (status == LED_OFF) {         /* 高电平熄灭 */
        value = readl(GPIO1_DR);
        value |= (1 << 3);
        writel(value, GPIO1_DR);
    }
}

/* 配置 CCGR1 时钟、MUX、PAD、GDIR，并默认关灯 */
static void led_init(void)
{
    u32 val = 0;

    /* 1. 使能 GPIO1 时钟：CCGR1 的 CG13（bit26~27） */
    val = readl(IMX6U_CCM_CCGR1);
    val &= ~(3 << 26);
    val |=  (3 << 26);
    writel(val, IMX6U_CCM_CCGR1);

    /* 2. 复用为 GPIO1_IO03（ALT5） */
    writel(5, SW_MUX_GPIO1_IO03);

    /* 3. 电气属性：0x10B0（正点原子标准值） */
    writel(0x10B0, SW_PAD_GPIO1_IO03);

    /* 4. GPIO1_IO03 设为输出 */
    val = readl(GPIO1_GDIR);
    val |= (1 << 3);
    writel(val, GPIO1_GDIR);

    /* 5. 默认关闭 LED */
    led_switch(LED_OFF);
}

/* ---------------- 文件操作集 ---------------- */

static int dtsled_open(struct inode *inode, struct file *filp)
{
    filp->private_data = &dtsled;
    return 0;
}

static int dtsled_release(struct inode *inode, struct file *filp)
{
    return 0;
}

static ssize_t dtsled_write(struct file *filp, const char __user *buf,
                            size_t count, loff_t *ppos)
{
    struct dtsled_dev *dev = (struct dtsled_dev *)filp->private_data;
    unsigned char databuf[1];
    int ret;

    (void)dev;

    /* 只接受 1 字节命令，防止 count > sizeof(databuf) 栈溢出 */
    if (count != 1)
        return -EINVAL;

    ret = copy_from_user(databuf, buf, count);
    if (ret)                         /* 成功返回 0，失败返回未拷贝字节数 */
        return -EFAULT;

    if (databuf[0] == LED_ON)
        led_switch(LED_ON);
    else if (databuf[0] == LED_OFF)
        led_switch(LED_OFF);
    else
        return -EINVAL;

    return count;                    /* 返回实际写入字节数 */
}

static const struct file_operations dtsled_fops = {
    .owner   = THIS_MODULE,
    .open    = dtsled_open,
    .write   = dtsled_write,
    .release = dtsled_release,
};

/* ---------------- 入口 ---------------- */

static int __init dtsled_init(void)
{
    int ret = 0;
    const char *status = NULL;
    u32 regdata[10];
    struct property *comppro = NULL;
    int i;

    /* 1. 注册字符设备号 */
    if (dtsled.major) {
        dtsled.devid = MKDEV(dtsled.major, 0);
        ret = register_chrdev_region(dtsled.devid, DTSLED_CNT, DTSLED_NAME);
    } else {
        ret = alloc_chrdev_region(&dtsled.devid, 0, DTSLED_CNT, DTSLED_NAME);
        dtsled.major = MAJOR(dtsled.devid);
        dtsled.minor = MINOR(dtsled.devid);
    }
    if (ret < 0)
        goto fail_devid;

    /* 2. 添加 cdev */
    cdev_init(&dtsled.cdev, &dtsled_fops);
    dtsled.cdev.owner = THIS_MODULE;
    ret = cdev_add(&dtsled.cdev, dtsled.devid, DTSLED_CNT);
    if (ret < 0)
        goto fail_cdev;

    /* 3. 自动创建设备节点 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    dtsled.class = class_create(DTSLED_NAME);
#else
    dtsled.class = class_create(THIS_MODULE, DTSLED_NAME);
#endif
    if (IS_ERR(dtsled.class)) {
        ret = PTR_ERR(dtsled.class);
        goto fail_class;
    }

    dtsled.device = device_create(dtsled.class, NULL, dtsled.devid,
                                  NULL, DTSLED_NAME);
    if (IS_ERR(dtsled.device)) {
        ret = PTR_ERR(dtsled.device);
        goto fail_device;
    }

    /* 4. 查找设备树节点 */
    dtsled.nd = of_find_node_by_path("/alphaled");
    if (dtsled.nd == NULL) {
        ret = -EINVAL;
        goto fail_findnd;
    }

    /* 5. 检查 reg 属性是否存在 */
    comppro = of_find_property(dtsled.nd, "reg", NULL);
    if (comppro == NULL) {
        ret = -EINVAL;
        goto fail_findpro;
    }

    ret = of_property_read_string(dtsled.nd, "status", &status);
    if (ret < 0)
        goto fail_rs;
    printk("status = %s\n", status);

    /* 6. 读 reg 属性到 regdata[10] */
    ret = of_property_read_u32_array(dtsled.nd, "reg", regdata, 10);
    if (ret < 0)
        goto fail_read32array;

    printk("reg data:\n");
    for (i = 0; i < 10; i++)
        printk("%#x ", regdata[i]);
    printk("\n");

    /* 7. 内存映射（必须检查返回值） */
    IMX6U_CCM_CCGR1      = ioremap(regdata[0], regdata[1]);
    SW_MUX_GPIO1_IO03    = ioremap(regdata[2], regdata[3]);
    SW_PAD_GPIO1_IO03    = ioremap(regdata[4], regdata[5]);
    GPIO1_DR             = ioremap(regdata[6], regdata[7]);
    GPIO1_GDIR           = ioremap(regdata[8], regdata[9]);

    if (!IMX6U_CCM_CCGR1 || !SW_MUX_GPIO1_IO03 ||
        !SW_PAD_GPIO1_IO03 || !GPIO1_DR || !GPIO1_GDIR) {
        ret = -ENOMEM;
        goto fail_ioremap;
    }

    /* 8. LED 硬件初始化 */
    led_init();

    return 0;

/* ---------------- 错误回滚（顺序与创建相反） ---------------- */
fail_ioremap:
    if (IMX6U_CCM_CCGR1)   iounmap(IMX6U_CCM_CCGR1);
    if (SW_MUX_GPIO1_IO03) iounmap(SW_MUX_GPIO1_IO03);
    if (SW_PAD_GPIO1_IO03) iounmap(SW_PAD_GPIO1_IO03);
    if (GPIO1_DR)          iounmap(GPIO1_DR);
    if (GPIO1_GDIR)        iounmap(GPIO1_GDIR);
fail_read32array:
fail_rs:
fail_findpro:
fail_findnd:
    device_destroy(dtsled.class, dtsled.devid);
fail_device:
    class_destroy(dtsled.class);
fail_class:
    cdev_del(&dtsled.cdev);
fail_cdev:
    unregister_chrdev_region(dtsled.devid, DTSLED_CNT);
fail_devid:
    return ret;
}

/* ---------------- 出口 ---------------- */

static void __exit dtsled_exit(void)
{
    /* 先关灯，再释放资源 */
    if (GPIO1_DR)
        led_switch(LED_OFF);

    if (IMX6U_CCM_CCGR1)   iounmap(IMX6U_CCM_CCGR1);
    if (SW_MUX_GPIO1_IO03) iounmap(SW_MUX_GPIO1_IO03);
    if (SW_PAD_GPIO1_IO03) iounmap(SW_PAD_GPIO1_IO03);
    if (GPIO1_DR)          iounmap(GPIO1_DR);
    if (GPIO1_GDIR)        iounmap(GPIO1_GDIR);

    cdev_del(&dtsled.cdev);
    unregister_chrdev_region(dtsled.devid, DTSLED_CNT);
    device_destroy(dtsled.class, dtsled.devid);
    class_destroy(dtsled.class);
}

module_init(dtsled_init);
module_exit(dtsled_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("leo");