# LED 直接操作寄存器驱动
### Linux 驱动编写流程

1. 编写驱动源码 `xxx.c`
2. 定义 `file_operations`
3. 注册字符设备
4. 编写 Makefile
5. `make` 生成 `xxx.ko`
6. 将 `xxx.ko` 放入 RootFS
7. 开发板执行 `insmod xxx.ko`
8. 创建 `/dev/xxx` 设备节点
9. APP 通过 `open/read/write/ioctl` 访问驱动
10. 使用 `rmmod xxx` 卸载驱动

调用关系：

```text
APP
 ↓
/dev/xxx
 ↓
file_operations
 ↓
驱动函数
 ↓
硬件
```
---

## 一、地址映射
1. 裸机LED灯实验，也就是直接操作IMX6ULL的寄存器。
2. Linux驱动开发也可以操作寄存器，Linux不能直接对寄存器物理地址进行读写操作，比如寄存器A物理地址为0x01010101 。裸机的时候可以直接对0x01010101这个物理直接操作，但是Linux下不行。因为Linux会使能MMU. MMU:1.完成虚拟空间到物理空间的映射，2.内存保护，设置存储器的访问权限，设置虚拟空间的缓冲特性。
- 在Linux里面操作的都是虚拟地址，所以需要先得到0x01010101这个物理地址对应的虚拟地址。
- 获得物理地址的虚拟地址，使用ioremap()函数用于获取指定物理地址空间对应的虚拟地址空间，定义在arch/arm/include/asm/io.h文件中，定义如下：示例代码41.1.1.1 ioremap函数 
- ```c
   #define ioremap(cookie,size) __arm_ioremap((cookie), (size), MT_DEVICE)
   void __iomem * __arm_ioremap(phys_addr_t phys_addr, size_t size, unsigned int mtype)
   { 
         return arch_ioremap_caller(phys_addr, size, mtype, __builtin_return_address(0));  
   }
   ```
- ioremap是个宏，有两个参数： cookie和 size，真正起作用的是函数 __arm_ioremap，此函数有三个参数和一个返回值，这些参数和返回值的含义如下：
- phys_addr：要映射给的物理起始地址。
- size：要映射的内存空间大小。
- mtype ioremap的类型，可以选择 MT_DEVICE、 MT_DEVICE_NONSHARED、MT_DEVICE_CACHED和 MT_DEVICE_WC ioremap函数选择 MT_DEVICE。
返回值： ：__iomem类型的指针，指向映射后的虚拟空间首地址。
- 第一个参数就是物理地址实际大小，第二个就是要转化的字节数量。0x01010101,开始10个地址转换ioremap(0x01010101, 10)
- 释放地址函数 iounmap()函数；卸载驱动的时候iounmpa(SW_MUX_GPIO1_IO03);

## 二、LED灯字符设备驱动框架搭建
1. uboot 下载系统失败，之前都能成功，突然不能下载怎么解决？
   - 首先，保证整个网段内开开发板的IP地址和Ubuntu的IP地址都是唯一的。测试ip地址有冲突时，改为应该未被占用的ip地址。
2. 驱动编写：1. 注册驱动函数和卸载驱动函数 2. 驱动入口函数和出口函数 3. 字符操作结构体 4.字符结构体成员具体实现
3. 初始化IO 写在驱动入口函数处 static int __init led_init(void)这个函数中
4. 初始化完成后测试，如果使用的是正点原子提供的Linux内核，这个时候LED灯默认是心跳灯，必须关闭心跳灯。