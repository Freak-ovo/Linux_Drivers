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


#define LED_MAJOR  200
#define LED_NAME    "led"

#define LEDOFF  0   /* 关闭LED */
#define LEDON   1   /* 打开LED */


/* 模块化编程 打开LED */
void led_switch(unsigned char state)
{
    unsigned int val = 0;
    if (state == LEDON)
    {
        val = readl(GPIO_DR);
        val &= ~(1 << 3);  /* 打开LED */
        writel(val, GPIO01_DR);
    }
    else if (state == LEDOFF)
    {
        val = readl(GPIO_DR);
        val |= (1 << 3);   /* 关闭LED */
        writel(val, GPIO01_DR);
    }
}


/* 寄存器物理地址 */
#define CCM_CCGR1_BASE          (0x020C406C)
#define SW_MUX_GPIO1_IO03_BASE  (0X020E0068)
#define SW_PAD_GPIO1_IO03_BASE  (0x020E02F4)
#define GPIO1_DR_BASE           (0x0209C000)
#define GPIO1_GDIR_BASE         (0x0209C004)

/* 地址映射后的虚拟地址 */
static void __iomem *IMX6U_CCM_CCGR1;
static void __iomem *SW_MUX_GPIO1_IO03;
static void __iomem *SW_PAD_GPIO1_IO03;
static void __iomem *GPIO1_DR;
static void __iomem *GPIO1_GDIR;




/*  */
static int led_open(struct inode *inode, struct file *filp)
{



    return 0;
}

static int led_release(struct inode *inode, struct file *filp)
{


    return 0;
}

static ssize_t led_write(struct file *filp,
                         const char __user *buf,
                         size_t count,
                         loff_t *ppos){

    unsigned int retvalue;
    unsigned char databuf[1];
    retvalue = copy_from_user(databuf, buf, count);
    if (retvalue < 0)
    {
        printk("kernel write faild!\r\n");
        return retvalue;
    }
    /* 处理用户空间数据，判断是否打开LED或关闭LED */
    if (databuf[0] == LEDON)
    {
        led_switch(LEDON);
    }
    else if (databuf[0] == LEDOFF)
    {
        led_switch(LEDOFF);
    }
    return 0;
}
/* 字符设备操作集 */
static  const struct file_operations led_fops={
    .owner = THIS_MODULE,
    .write = led_write,
    .open = led_open,
    .release = led_release,

};


/* 入口函数 */
static int __init led_init(void){
    
    unsigned int ret = 0;
    unsigned int val = 0;
    /* IO初始化
     * 1. 地址映射
     * */

    IMX6U_CCM_CCGR1 = ioremap(CCM_CCGR1_BASE, 4);   
    SW_MUX_GPIO1_IO03 = ioremap(SW_MUX_GPIO1_IO03_BASE, 4); 
    SW_PAD_GPIO1_IO03 = ioremap(SW_PAD_GPIO1_IO03_BASE, 4); 
    GPIO1_DR = ioremap(GPIO1_DR_BASE, 4);   
    GPIO1_GDIR = ioremap(GPIO1_GDIR_BASE, 4);   

    /* 2.初始化 使能GPIO1时钟*/
    val = readl(IMX6U_CCM_CCGR1);
    val &= ~(3 << 26);  /* 清除以前的设置 */
    val |= (3 << 26);   /* bit26~27置1 */
    writel(val, IMX6U_CCM_CCGR1);  /* 设置bit26~27为1，GPIO时钟使能 */

    /* 3. 设置GPIO1_IO03的复用功能，复用为GPIO1_IO03,最后设置为IO属性 */
    writel(5, SW_MUX_GPIO1_IO03);  /* 设置复用功能，GPIO1_IO03 */

    /* 寄存器 SW_PAD_GPIO01_IO03 */
    writel(0x10B0, SW_PAD_GPIO1_IO03);  /* 设置IO属性，GPIO1_IO03 */

    /* 4. 设置GPIO_IO03 为输出功能 */
    val = readl(GPIO1_GDIR);
    val &= ~(1 << 3);   /* 清除以前的设置 */
    val |= 1 << 3;      /* 打开LED 设置为输出*/
    writel(val, GPIO1_DIR);

    /* 5. 默认关闭LED */
    val = readl(GPIO_DR);
    val |= (1 << 3);
    writel(val, GPIO01_DR);



    /* 1. 注册字符设备 */
    /* register_led(unsigned int major, const char *name, 
                const struct file_operations *fops); */
    ret = register_chrdev(LED_MAJOR, LED_NAME, &led_fops);
    if (ret < 0){
        printk("led_init failed\r\n");
        return -EIO;

    }

    printk("led_init \r\n");

    return 0;


}


/* 出口函数 */
static void __exit led_exit(void){

    unsigned int val = 0;
    /* 关闭LED */
    val = readl(GPIO_DR);
    val |= (1 << 3);
    writel(val, GPIO01_DR);
    /* 1. 取消地址映射 */
    iounmap(IMX6U_CCM_CCGR1);
    iounmap(SW_MUX_GPIO1_IO03);
    iounmap(SW_PAD_GPIO1_IO03);
    iounmap(GPIO1_DR);
    iounmap(GPIO1_GDIR);

    /* 注销字符 */
    unregister_chrdev(LED_MAJOR, LED_NAME);
    printk("led_exit\r\n");


}



/* 注册驱动函数加载和卸载 */
module_init(led_init);
module_exit(led_exit);
MODULE_LICENSE("GPL");  /* 许可证 */
MODULE_AUTHOR("leo");  /* 作者 */
MODULE_DESCRIPTION("led driver");  /* 描述 */
