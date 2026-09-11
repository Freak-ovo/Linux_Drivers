# LED新字符设备驱动

## 一、新字符设备驱动原理
1. 以前的缺点
使用register_chrdev() 函数注册字符设备，浪费了很多次设备号，而且需要我们手动指定主设备号。
2. 新的设备驱动
- 注册设备
    ``` c
    int alloc_chrdev_region(dev_t *dev, unsigned baseminor, unsigned count, const char *name)
    ```
    dev：指向一个dev_t类型的指针，用于存储分配的设备号。
    baseminor：基础次设备号，count：设备数量，name：设备名称。
    返回值：0 成功，-1 失败。
    count：设备数量。
    name：设备名称。
- 卸载驱动
    ``` c
    int unregister_chrdev_region(dev_t dev, unsigned count)
    ```
    dev：设备号，count：设备数量。
    返回值：0 成功，-1 失败。
3. 指定设备号
   如果指定设备号话，那么函数是register_chrdev_region()，函数原型是
    ``` c
    int register_chrdev_region(dev_t from, unsigned count, const char *name)
    ```
    from：设备号，count：设备数量，name：设备名称。
    返回值：0 成功，-1 失败。
    一般是给定主设备号，然后使用MKDEV构建完整的dev_t，一般次设备号选择0。

4. 实际的驱动编写
   考虑完善两种情况，给定主设备号和没有定义主设备号。
   给定主设备号：使用register_chrdev_region()函数注册设备号。
   没有定义主设备号：使用alloc_chrdev_region()函数注册设备号。
5. 字符设备注册
   cdev结构体表示字符设备驱动，然后使用cdev_init()函数来初始化cdev。
   ``` c
   cdev_init(struct cdev *cdev, const struct file_operations *fops)
   ```
   cdev：指向cdev结构体的指针，fops：指向file_operations结构体的指针。
   返回值：0 成功，-1 失败。
   初始化完成后，cdev以后，使用cdev_add()函数来添加Linux内核。

# 二、自动创建设备节点
1. 在以前的实验中，都需要手动调用mknod创建设备节点。为此2.6内核引入了udev机制。替换devfs。udev机制提供热插拔管理。可以在加载驱动的时候自动创建/dev/xx 设备文件。busybox提供了udev的简化版本。udev是用户程序，在Linux下通过udev来实现设备文件的创建与删除，udev可以检测系统中硬件设备状态。可以根据系统在硬件设备状态来创建或者删除文件设备。
---
而是 Linux 内核的一种命名/标记习惯

__init  → 初始化代码
__exit  → 卸载代码
__user  → 用户空间地址
__iomem → IO寄存器地址
---



---

## 驱动初始化总结
### newchrled 字符设备驱动流程
```text
insmod newchrled.ko
        ↓
newchrled_init()
        ↓
ioremap()
        ↓
配置 GPIO 时钟
        ↓
配置 GPIO1_IO03 复用
        ↓
配置 GPIO 输出方向
        ↓
申请设备号
        ↓
cdev_init()
        ↓
cdev_add()
        ↓
class_create()
        ↓
device_create()
        ↓
生成 /dev/newchrled 设备节点
```

Linux字符设备驱动
=
把硬件注册成 /dev/xxx，
再通过 file_operations
把APP的 open/write/read
转到驱动函数中，
最后由驱动函数操作硬件。
---

## 三、文件的私有数据
1. 在open()函数中，设置filp-private_data 为newchrled_dev结构体的指针。
2. 在release()函数中，将filp-private_data 指针设置为NULL。
3. 在write()函数中，使用filp-private_data 指针来操作newchrled_dev结构体。
4. 在read()函数中，使用filp-private_data 指针来操作newchrled_dev结构体。