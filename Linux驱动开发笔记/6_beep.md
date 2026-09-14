---

# Linux 驱动最重要的思想: 分层与解耦
整个过程是: 应用程序 -> 设备文件/dev/beep -> 驱动程序 -> Linux 内核子系统 -> 设备树描述的硬件资源 -> 真实硬件

例如控制蜂鸣器:
应用程序 -> dev/beep -> 字符设备驱动 ->gpio 子系统 -> gpio_io01 -> 蜂鸣器

# 驱动构成
一. 核心数据与接口
驱动的本质是吧接口暴露给应用层
2个结构体 
struct beep_dev: 用一个结构体吧所以所有资源打包
struct file_operations beep_fops: 把应用层的open/read/write/close绑定到驱动函数里面

## 二. 文件操作接口(应用层触发)

## 三、驱动入口 beep_init（insmod 执行）
1. 解析设备树：of_find_compatible_node() 按 compatible 找节点
                of_get_named_gpio() 从属性取 GPIO 编号
2. 申请配置 GPIO：gpio_request() -> gpio_direction_output()
3. 申请设备号：alloc_chrdev_region()
4. 注册字符设备：cdev_init() 绑 fops -> cdev_add()
5. 创建节点：class_create() -> device_create() 生成 /dev/beep
6. 失败用 goto 标签逆序回滚

## 四、驱动出口 beep_exit（rmmod 执行，严格逆序）
1. gpio_set_value() 关硬件 -> gpio_free()
2. device_destroy() -> class_destroy()
3. cdev_del()
4. unregister_chrdev_region()
