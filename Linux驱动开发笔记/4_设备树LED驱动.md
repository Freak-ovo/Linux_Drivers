# 设备树 LED
在新字符设备驱动实验中，我们直接驱动文件newchrled.c中定义的寄存器物理地址，然后使用io_remap函数进行内存映射，得到了对应的虚拟地址，最后操作寄存器的虚拟地址完成对GPIO的初始化。
使用设备树来向Linux内核传递相关的寄存器物理地址，Linux驱动文件OF函数从设备树中获取所需的属性值，然后使用获取到的属性值来初始化相关IO。
1. 在 imxull-alientek-emmc.dts 文件中创建相应的设备节点
2. 编写驱动程序，获取设备树中的相关属性值。
3. 使用获取到的有关属性值来初始化LED所使用的GPIO。

利用设备树驱动LED框架
> 硬件(LED) -> 设备树(.dts) -> Platform Device -> Platform Driver
Platform Device
> 系统启动时：加载 Device Tree -> 解析 Device Tree -> 生成 Platform_device -> 内核中出现 struct platform_device(里面会保存:设备名称、compatible、资源信息、GPIO、中断)
Platform Driver
> 其实LED驱动其实就是一个结构体struct platform_driver led_driver 当驱动注册时 platform_driver_register();内核会从设备树文件和驱动文件完成匹配，匹配成功后调用probe()

---

# 设备树 LED 驱动学习笔记

> 目标：把"寄存器地址写死在驱动里"改成"地址写进设备树，驱动用 OF 函数读出来"。
> 环境：IMX6ULL + 正点原子 imx6ull-alientek-emmc.dts + Linux 4.1.15。

---

## 一、整体框架

### 1.1 先理清楚要做什么

前面两次实验，寄存器物理地址都是直接写在驱动 .c 文件里的，比如：

```c
#define CCM_CCGR1_BASE  0x020C4068
```

这样做的坏处很明显：换一块板子、改一个引脚，就得改代码重新编译，硬件信息全泄漏在驱动里。

设备树就是为了解决这个问题——把硬件描述（地址、引脚、中断号）从驱动代码里搬到 .dts 文件里，驱动只负责"怎么操作"，不负责"操作的是哪个地址"。

### 1.2 内核启动时到底发生了什么

```
U-Boot 加载 dtb
      ↓
内核解析 dtb，每个有 compatible 的节点生成一个 platform_device
      ↓
/sys/bus/platform/devices/ 下能看到这些设备
      ↓
驱动 platform_driver 注册时，按 compatible 字符串去匹配
      ↓
匹配成功 → 调用驱动的 probe()
```

### 1.3 两条学习路线

正点原子这一章讲的是"字符设备 + 设备树"，后面还有一章讲"平台总线 + 设备树"。两者的区别就在"谁去找设备"：

| 对比项 | 路线 A：字符设备 + DT（dtsled.c） | 路线 B：平台总线 + DT（platled.c） |
|--------|-----------------------------------|-------------------------------------|
| 驱动形态 | 自己写 cdev，注册字符设备 | 写 platform_driver，靠内核匹配 |
| 怎么找节点 | 自己调 of_find_node_by_path | 内核按 compatible 自动匹配 |
| 谁触发驱动 | APP 调 open() 触发 open 回调 | 内核匹配成功后自动调 probe() |
| 取地址方式 | of_property_read_u32_array | platform_get_resource |
| 学到的东西 | 设备树怎么用 | 平台总线怎么用 |

**建议顺序**：先把路线 A 跑通，理解 OF 函数怎么读设备树，再学路线 B。否则直接上平台总线，容易混淆"设备树"和"总线"这两个独立的概念。

### 1.4 路线 A 的完整执行流程

```
① 改 dts：根节点下加 alphaled 节点，写 reg、status、compatible
② make dtbs 编译出新的 dtb，更新到板子上
③ 驱动 init 里：register_chrdev_region → cdev_add → class_create → device_create
④ of_find_node_by_path("/alphaled") 找到节点
⑤ of_property_read_u32_array 把 reg 读成 u32[10]
⑥ ioremap 每组物理地址 → 得到虚拟地址指针
⑦ led_init 配寄存器：时钟 → 复用 → 电气 → 方向 → 默认关灯
⑧ APP write(1) → 驱动 write → led_switch → 清 GPIO1_DR 的 bit3
```

---

## 二、修改设备树

### 2.1 节点加在哪里

放在**根节点下的一级子节点**：

- of_find_node_by_path 路径最短，就一个 /alphaled，不容易写错
- 一级节点启动时会被扫描生成 platform_device，路线 B 可以直接用
- 不要塞进 soc { } 或 iomuxc { } 里面，路径变长了容易出问题

### 2.2 dts 节点内容

在 arch/arm/boot/dts/imx6ull-alientek-emmc.dts 的根节点 / { } 里加上：

```dts
alphaled {
    #address-cells = <1>;    /* reg 里地址占 1 个 cell（32 位） */
    #size-cells    = <1>;    /* reg 里长度占 1 个 cell */
    compatible = "atkalpha-led";
    status = "okay";

    reg = <0X020C406C 0X04    /* CCM_CCGR1        时钟门控 */
           0X020E0068 0X04    /* SW_MUX_GPIO1_IO03 复用 */
           0X020E02F4 0X04    /* SW_PAD_GPIO1_IO03 电气属性 */
           0X0209C000 0X04    /* GPIO1_DR          数据寄存器 */
           0X0209C004 0X04>;  /* GPIO1_GDIR        方向寄存器 */
};
```

reg 的格式是 `<地址1 长度1 地址2 长度2 ...>`，成对出现。驱动里 of_property_read_u32_array 会把这些读成一个 u32 数组，下标 0/1 是第 1 组，2/3 是第 2 组，以此类推。

注意：文件名是 imx6ull-alientek-emmc.dts，不是 imxull，别写错。

### 2.3 编译并更新 dtb

```bash
# 内核源码根目录
make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- dtbs

# 产物：arch/arm/boot/dts/imx6ull-alientek-emmc.dtb
# 拷到板子（tftp / scp / SD 卡都行），替换 /boot 下同名 dtb，重启
```

板子上验证节点有没有生效：

```bash
ls /proc/device-tree/alphaled/
# 应该能看到 reg、status、compatible

hexdump -C /proc/device-tree/alphaled/reg
# 确认地址值是否和 dts 里写的一致
```

---

## 三、编写驱动

### 3.1 头文件

这一步很重要，缺了 linux/fs.h 会报一堆 "incomplete type" 错误（我实际踩过这个坑）：

```c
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
#include <linux/io.h>          /* readl / writel / ioremap */
#include <linux/uaccess.h>     /* copy_from_user */
#include <linux/fs.h>          /* struct file / file_operations / register_chrdev_region */
#include <linux/version.h>     /* class_create 版本兼容 */
```

linux/ide.h 是 IDE 硬盘驱动用的，和字符设备无关，建议删掉。

### 3.2 常用的 OF 函数

这一章用到的就四个，记住就够：

| 函数 | 作用 |
|------|------|
| of_find_node_by_path("/alphaled") | 按路径找节点，返回 struct device_node * |
| of_find_property(nd, "reg", NULL) | 检查属性是否存在 |
| of_property_read_u32_array(nd, "reg", regdata, 10) | 把 reg 读成 u32[10] |
| of_property_read_string(nd, "status", &s) | 读字符串属性 |

### 3.3 init 函数骨架

```c
static int __init dtsled_init(void)
{
    u32 regdata[10];
    struct device_node *nd;

    /* ① 注册字符设备 */
    alloc_chrdev_region(&dtsled.devid, 0, 1, "dtsled");
    cdev_init(&dtsled.cdev, &dtsled_fops);
    cdev_add(&dtsled.cdev, dtsled.devid, 1);
    /* class_create、device_create 略 */

    /* ② 从设备树拿节点和 reg */
    nd = of_find_node_by_path("/alphaled");
    if (!nd) return -EINVAL;

    of_property_read_u32_array(nd, "reg", regdata, 10);

    /* ③ ioremap 得到 5 个虚拟地址（必须判空） */
    IMX6U_CCM_CCGR1   = ioremap(regdata[0], regdata[1]);
    SW_MUX_GPIO1_IO03 = ioremap(regdata[2], regdata[3]);
    SW_PAD_GPIO1_IO03 = ioremap(regdata[4], regdata[5]);
    GPIO1_DR          = ioremap(regdata[6], regdata[7]);
    GPIO1_GDIR        = ioremap(regdata[8], regdata[9]);

    /* ④ 配置寄存器 */
    led_init();

    return 0;
}
```

### 3.4 led_init 四步走

顺序不能乱，先开时钟再配引脚：

```c
static void led_init(void)
{
    u32 val;

    /* 1. 开时钟：CCGR1 的 CG13 置 11（bit26~27） */
    val = readl(IMX6U_CCM_CCGR1);
    val &= ~(3 << 26);
    val |=  (3 << 26);
    writel(val, IMX6U_CCM_CCGR1);

    /* 2. 复用：GPIO1_IO03 选 ALT5（GPIO 功能） */
    writel(5, SW_MUX_GPIO1_IO03);

    /* 3. 电气属性：正点原子标准值 0x10B0 */
    writel(0x10B0, SW_PAD_GPIO1_IO03);

    /* 4. 方向：GPIO1_IO03 设为输出 */
    val = readl(GPIO1_GDIR);
    val |= (1 << 3);
    writel(val, GPIO1_GDIR);

    led_switch(LED_OFF);   /* 默认关灯 */
}
```

### 3.5 写函数

APP 端 write(fd, "1", 1) → 驱动 dtsled_write → copy_from_user 拿数据 → led_switch(1) → 清 GPIO1_DR 的 bit3（低电平点亮，这是正点原子板子的逻辑）。

需要注意的两个点：
- copy_from_user 成功返回 0，失败返回"未拷贝的字节数"，所以判断是 `if (ret)` 而不是 `if (ret < 0)`
- write 的 count 参数要校验，databuf 只有 1 字节，APP 传 100 就会栈溢出

---

## 四、路线 B：平台总线 + 设备树（后续章节）

这一章先跑通路线 A 就行，路线 B 留到后面学。这里先记一下和路线 A 的区别，方便对比：

| 对比项 | 路线 A | 路线 B |
|--------|--------|--------|
| 找设备 | 驱动自己 of_find_node_by_path | 内核按 compatible 自动匹配 |
| 入口 | module_init 里注册 cdev | module_init 里 platform_driver_register |
| 取地址 | of_property_read_u32_array | platform_get_resource |
| 映射 | ioremap | devm_ioremap_resource（自动释放） |
| 调用时机 | APP open 时 | 驱动注册后立刻 probe |

probe 函数骨架（先有个印象，后面再细学）：

```c
static int led_probe(struct platform_device *pdev)
{
    struct resource *res;
    int i;

    for (i = 0; i < 5; i++) {
        res = platform_get_resource(pdev, IORESOURCE_MEM, i);
        addr[i] = devm_ioremap_resource(&pdev->dev, res);
        if (IS_ERR(addr[i])) return PTR_ERR(addr[i]);
    }

    led_init();
    /* cdev 系列注册略 */

    return 0;
}

static const struct of_device_id led_of_match[] = {
    { .compatible = "atkalpha-led" },
    { }
};

static struct platform_driver led_driver = {
    .probe  = led_probe,
    .remove = led_remove,
    .driver = {
        .name           = "imx6ull-led",
        .of_match_table = led_of_match,   /* 匹配靠这个 */
    },
};

module_platform_driver(led_driver);
```

最关键的一点：of_match_table 里的 compatible 必须和 dts 节点里的字符串**完全一致**，差一个字母都匹配不上，probe 就不会调用。

---

## 五、踩坑记录

编译和调试过程中遇到的问题，记下来方便以后查：

| 现象 | 原因 | 解决 |
|------|------|------|
| make 报 "No rule to make target 'xxx.o'" | obj-m 里的 .o 名字和实际 .c 文件不一致 | 改 obj-m 为实际文件名 |
| dereferencing pointer to incomplete type | 缺 `#include <linux/fs.h>` | 补上 |
| implicit declaration of register_chrdev_region | 同上，缺 linux/fs.h | 同上 |
| class_create 参数报错 | 内核 6.4+ 改成单参数 | 用 #if LINUX_VERSION_CODE 兼容 |
| probe 不调用 | compatible 写错 或 dts 没编进 dtb | cat /proc/device-tree/alphaled/compatible 核对 |
| of_find_node_by_path 返回 NULL | 路径写错 或 dtb 没更新 | 看 /proc/device-tree/ 下有没有该节点 |
| insmod 成功但灯不亮 | 寄存器顺序错 或漏配 GDIR | dmesg 打印 regdata 核对，先 devmem 手动验证 |
| ioremap 后 writel 内核 oops | ioremap 返回 NULL 没判空 | 每次 ioremap 后 `if (!ptr)` |
| copy_from_user 判断写错 | 成功返回 0，失败返回未拷贝字节数 | 写 `if (ret)` 不是 `if (ret < 0)` |
| write 栈溢出 | databuf[1] 但 count 没校验 | `if (count != 1) return -EINVAL;` |
| vermagic 不匹配 | 模块和板子内核版本不一致 | modinfo xxx.ko 看 vermagic，重编 |

---

## 六、小结

设备树本质上是"把硬件描述从驱动代码搬到 dts 文件里"，驱动逻辑（配时钟、复用、电气、方向、数据）一点没变，变的只是"地址从哪来"。

路线 A 学会 OF 函数怎么从设备树里取数据，路线 B 学会 platform 总线怎么按 compatible 自动匹配。先把 A 跑通，再学 B，最后用 devm_* 系列函数把资源管理自动化，就基本能把这一章的驱动写完整了。
```