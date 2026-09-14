# GPIO LED 字符设备驱动学习文档

## 1. 项目概述

本驱动基于 **NXP i.MX6ULL** 平台，实现了一个 GPIO LED 字符设备驱动。驱动从设备树中读取 LED 所使用的 GPIO 编号，申请并配置该 GPIO，然后通过 `/dev/gpioled` 设备节点向用户空间提供读写接口，实现 LED 的点亮、熄灭和状态查询。8

适用平台：i.MX6ULL（ARM Cortex-A7）
内核版本：Linux 4.x / 5.x
交叉编译工具链：`arm-linux-gnueabihf-gcc`8

---

## 2. 整体架构

```
┌─────────────────────────────────────────────┐
│              用户空间 (User Space)           │
│   echo 1 > /dev/gpioled    ← 点亮 LED       │
│   echo 0 > /dev/gpioled    ← 熄灭 LED       │
│   cat /dev/gpioled         ← 读取状态       │
└──────────────────┬──────────────────────────┘
                   │ VFS (open/read/write/close)
┌──────────────────▼──────────────────────────┐
│              内核空间 (Kernel Space)         │
│  ┌──────────────────────────────────────┐   │
│  │  字符设备驱动 (gpioled_drv)           │   │
│  │  led_open  → 保存私有数据             │   │
│  │  led_read  → gpio_get_value          │   │
│  │  led_write → gpio_set_value          │   │
│  │  led_release                         │   │
│  └──────────────────┬───────────────────┘   │
│                     │                        │
│  ┌──────────────────▼───────────────────┐   │
│  │  GPIO 子系统                          │   │
│  │  of_find_node_by_path("/gpioled")    │   │
│  │  of_get_named_gpio("led-gpio")       │   │
│  │  gpio_request / gpio_direction_output│   │
│  └──────────────────┬───────────────────┘   │
└─────────────────────┼───────────────────────┘
                      │ 物理 GPIO 引脚
┌─────────────────────▼───────────────────────┐
│              硬件层 (Hardware)               │
│   i.MX6ULL GPIO1_IO03  →  LED（低电平点亮）  │
└─────────────────────────────────────────────┘
```

---

## 3. 驱动加载流程

驱动通过 `module_init(led_init)` 注册入口函数，`insmod` 时按以下顺序执行：

```
led_init()
  │
  ├─ 1. alloc_chrdev_region()     ← 自动分配设备号
  │
  ├─ 2. cdev_init()               ← 初始化 cdev，绑定 fops
  │
  ├─ 3. cdev_add()                ← 将 cdev 添加到内核
  │
  ├─ 4. class_create()            ← 创建类 /sys/class/gpioled
  │
  ├─ 5. device_create()           ← 创建设备 /dev/gpioled
  │
  ├─ 6. of_find_node_by_path()    ← 查找设备树节点 /gpioled
  │
  ├─ 7. of_get_named_gpio()       ← 获取 GPIO 编号
  │
  ├─ 8. gpio_request()            ← 申请 GPIO
  │
  └─ 9. gpio_direction_output()   ← 配置为输出，默认高电平（灭）
```

**关键点**：每一步都可能失败，失败时必须释放之前已申请的所有资源（`goto` 错误处理链）。

---

## 4. 驱动卸载流程

驱动通过 `module_exit(led_exit)` 注册退出函数，`rmmod` 时按**与加载相反的顺序**释放资源：

```
led_exit()
  │
  ├─ 1. gpio_set_value(1)         ← 关灯（高电平熄灭）
  │
  ├─ 2. gpio_free()               ← 释放 GPIO
  │
  ├─ 3. device_destroy()          ← 销毁 /dev/gpioled
  │
  ├─ 4. class_destroy()           ← 销毁类
  │
  ├─ 5. cdev_del()                ← 删除 cdev
  │
  └─ 6. unregister_chrdev_region()← 注销设备号
```

---

## 5. 核心数据结构

### 5.1 设备结构体

```c
struct gpioled_dev {
    dev_t devid;                /* 设备号（32位：高12位主设备号，低20位次设备号） */
    int major;                  /* 主设备号 */
    int minor;                  /* 次设备号 */
    struct cdev cdev;           /* 字符设备核心结构 */
    struct class *class;        /* 设备类，用于在 /sys/class 下创建条目 */
    struct device *device;      /* 设备，用于在 /dev 下自动创建设备节点 */
    struct device_node *nd;     /* 设备树节点指针 */
    int led_gpio;               /* LED 所使用的 GPIO 编号 */
};
```

### 5.2 文件操作集合

```c
static const struct file_operations gpioled_fops = {
    .owner   = THIS_MODULE,     /* 模块所有者，防止模块在使用时被卸载 */
    .open    = led_open,        /* 打开设备 */
    .release = led_release,     /* 关闭设备 */
    .read    = led_read,        /* 读取 LED 状态 */
    .write   = led_write,       /* 控制 LED 亮灭 */
};
```

---

## 6. 关键 API 说明

| API | 头文件 | 功能 |
| ------ |------ |------ |
| `alloc_chrdev_region()` | `<linux/cdev.h>` | 动态分配字符设备号 |
| `cdev_init()` | `<linux/cdev.h>` | 初始化 cdev，绑定 file_operations |
| `cdev_add()` | `<linux/cdev.h>` | 将 cdev 注册到内核 |
| `class_create()` | `<linux/device.h>` | 创建设备类 |
| `device_create()` | `<linux/device.h>` | 创建设备，自动生成 /dev 节点 |
| `of_find_node_by_path()` | `<linux/of.h>` | 根据路径查找设备树节点 |
| `of_get_named_gpio()` | `<linux/of_gpio.h>` | 从设备树属性获取 GPIO 编号 |
| `gpio_request()` | `<linux/gpio.h>` | 申请 GPIO |
| `gpio_direction_output()` | `<linux/gpio.h>` | 配置 GPIO 为输出并设置初始电平 |
| `gpio_set_value()` | `<linux/gpio.h>` | 设置 GPIO 电平 |
| `gpio_get_value()` | `<linux/gpio.h>` | 读取 GPIO 电平 |
| `gpio_free()` | `<linux/gpio.h>` | 释放 GPIO |

---

## 7. 设备树配置

在设备树源文件（`.dts`）中添加以下节点：

```dts
/ {
    gpioled {
        compatible = "my,gpioled";
        led-gpio = <&gpio1 3 GPIO_ACTIVE_LOW>;  /* GPIO1_IO03，低电平有效 */
        status = "okay";
    };
};
```

**字段说明**：

- `compatible`：兼容性字符串，驱动通过它匹配设备（本驱动用路径查找，此字段暂未使用）
- `led-gpio`：自定义属性，指定 LED 连接的 GPIO
    - `&gpio1`：引用 GPIO1 控制器
    - `3`：GPIO1 的第 3 号引脚（即 GPIO1_IO03）
    - `GPIO_ACTIVE_LOW`：低电平有效（LED 另一端接 VCC，GPIO 输出低电平时点亮）

---

## 8. 编译与部署

### 8.1 Makefile

```makefile
KERNEL_DIR ?= /home/leo/linux/kernel/linux-imx-rel_imx_4.1.15_2.1.0_ga
ARCH ?= arm
CROSS_COMPILE ?= arm-linux-gnueabihf-

obj-m += gpioled.o

all:
	make -C $(KERNEL_DIR) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) M=$(PWD) modules

clean:
	make -C $(KERNEL_DIR) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) M=$(PWD) clean
```

将 `KERNEL_DIR` 替换为你实际的内核源码路径。

### 8.2 编译

```bash
make
```

编译成功后生成 `gpioled.ko`。

### 8.3 部署到开发板

```bash
# 通过 NFS 或 scp 拷贝到开发板
scp gpioled.ko root@192.168.1.100:/home/
```

### 8.4 加载与测试

```bash
# 加载驱动
insmod gpioled.ko

# 查看内核打印信息
dmesg | tail

# 点亮 LED
echo 1 > /dev/gpioled

# 熄灭 LED
echo 0 > /dev/gpioled

# 读取当前状态
cat /dev/gpioled

# 卸载驱动
rmmod gpioled
```

---

## 9. 常见问题排查

### 9.1 `gpioled node not found!`

- 检查设备树中是否有 `/gpioled` 节点
- 确认设备树已编译并烧录到开发板
- 用 `ls /proc/device-tree/gpioled` 确认节点存在

### 9.2 `gpio_request failed`

- GPIO 可能已被其他驱动占用
- 检查设备树中该 GPIO 是否被 pinctrl 或其他节点引用
- 用 `cat /sys/kernel/debug/gpio` 查看 GPIO 占用情况

### 9.3 LED 不亮

- 检查硬件接线是否正确（LED 正极接 VCC，负极接 GPIO）
- 确认 `GPIO_ACTIVE_LOW` 是否与硬件匹配
- 用万用表测量 GPIO 引脚电平变化

### 9.4 `insmod` 后无 `/dev/gpioled`

- 检查 `device_create()` 是否成功
- 确认 `udev` 或 `mdev` 服务正在运行
- 手动创建：`mknod /dev/gpioled c <major> 0`

---

## 10. 下一步学习方向

当你掌握当前写法后，可以逐步进阶：

| 阶段 | 内容 | 说明 |
| ------ |------ |------ |
| 当前 | 手动查找设备树节点 + 字符设备 | 理解字符设备注册流程 |
| 下一步 | **Platform 驱动框架** | 用 `compatible` 自动匹配，`probe` 中初始化 |
| 再下一步 | **GPIO 描述符接口** | `devm_gpiod_get()` 替代 `of_get_named_gpio()` + `gpio_request()` |
| 进阶 | **设备树 pinctrl** | 在设备树中配置引脚复用和电气属性 |
| 进阶 | **中断驱动** | 用 `request_irq()` 处理按键中断 |
| 进阶 | **sysfs 接口** | 通过 `/sys/class/gpioled/` 提供属性文件 |

---

## 11. 参考资料

- 《Linux 设备驱动程序（第三版）》—— LDD3
- 《嵌入式 Linux 应用开发完全手册》—— 韦东山
- Linux 内核文档：`Documentation/driver-api/gpio/`
- NXP i.MX6ULL 参考手册：`IMX6ULLRM.pdf`

---

**作者**：leo
**日期**：2026-10-23
**许可证**：GPL

