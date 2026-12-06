# =========================================================
# Linux 字符设备驱动外部模块 Makefile
# 目标平台：ARM / i.MX6ULL
# =========================================================


# Linux 内核源码目录
# 这里必须指向“已经配置并编译过”的内核源码目录
# 目录中应该已经有 .config、Module.symvers、
# include/generated/autoconf.h 等文件
KERNELDIR := /home/leo/workspace/Linux/LinuxCore


# 获取当前驱动源码所在目录
# $(shell pwd) 会执行 Linux 的 pwd 命令
# 例如：
# /home/leo/Linux_Drivers/1_字符设备驱动
CURRENT_PATH := $(shell pwd)


# 指定目标 CPU 架构为 ARM
# i.MX6ULL 使用 ARM Cortex-A7，因此这里是 arm
ARCH := arm


# 指定 ARM 交叉编译工具链前缀
# Linux 内核构建系统会自动在后面添加 gcc、ld、objcopy 等
#
# 例如：
# $(CROSS_COMPILE)gcc
# 最终变成：
# arm-linux-gnueabihf-gcc
CROSS_COMPILE := /home/leo/toolchains/gcc-linaro-4.9.4-2017.01-x86_64_arm-linux-gnueabihf/bin/arm-linux-gnueabihf-


# 指定要编译成内核模块的目标文件
#
# chrdevbase.o
#     ↓
# 内核构建系统
#     ↓
# chrdevbase.ko
#
# obj-m 表示将该目标编译成可动态加载的内核模块
obj-m := chrdevbase.o


# 默认目标
# 执行 make 时，会进一步执行 kernel_modules
build: kernel_modules


# 编译内核模块
kernel_modules:

	# 调用 Linux 内核自身的 Makefile
	#
	# -C $(KERNELDIR)
	#     先进入 Linux 内核源码目录执行 make
	#
	# ARCH=$(ARCH)
	#     指定目标架构为 ARM
	#
	# CROSS_COMPILE=$(CROSS_COMPILE)
	#     指定 ARM 交叉编译工具链
	#
	# M=$(CURRENT_PATH)
	#     告诉内核：需要编译的外部模块源码在当前目录
	#
	# modules
	#     表示编译外部内核模块
	$(MAKE) -C $(KERNELDIR) \
		ARCH=$(ARCH) \
		CROSS_COMPILE=$(CROSS_COMPILE) \
		M=$(CURRENT_PATH) modules


# 清理驱动编译产生的中间文件
clean:

	# 调用内核构建系统清理当前模块
	$(MAKE) -C $(KERNELDIR) \
		ARCH=$(ARCH) \
		CROSS_COMPILE=$(CROSS_COMPILE) \
		M=$(CURRENT_PATH) clean