# =========================================================================
# 终极清爽版 Makefile (源码与构建完全分离)
# 功能：一键编译 内核驱动(.ko)、用户空间应用(app)、设备树(.dtb)
# =========================================================================

# ==========================================
# 1. 基础路径与工具链配置
# ==========================================
# 内核源码目录 (必须指向已编译过的内核源码)
KERNELDIR := /home/leo/workspace/Linux/LinuxCore

# 获取当前工程所在的绝对路径
CURRENT_PATH := $(shell pwd)

# 目标架构与交叉编译工具链前缀
ARCH := arm
CROSS_COMPILE := /home/leo/toolchains/gcc-linaro-4.9.4-2017.01-x86_64_arm-linux-gnueabihf/bin/arm-linux-gnueabihf-

# 提取出具体的交叉编译器 gcc 和 内核源码树里的设备树编译器 dtc
CROSS_GCC := $(CROSS_COMPILE)gcc
DTC := $(KERNELDIR)/scripts/dtc/dtc

# ==========================================
# 2. 目录结构定义
# ==========================================
# 源码目录 (存放你的 .c 和 .dts 文件)
SRC_DIR := $(CURRENT_PATH)/src
# 最终产物输出目录 (存放 .ko, app, .dtb)
BUILD_DIR := $(CURRENT_PATH)/build
# 临时编译目录 (专门存放 .o, .cmd 等编译中间垃圾，保持根目录整洁)
TMP_DIR := $(CURRENT_PATH)/.tmp

# ==========================================
# 3. 目标文件定义
# ==========================================
# 驱动模块名
MODULE_NAME := semaphore
# 用户空间应用名 (全大写变量名更符合规范)
APP_TARGET := semaphore
# 用户空间应用源码
APP_SRC := semaphoreapp.c
# 设备树源文件与目标文件
DTS_FILE := imx6ull-alientek-emmc.dts
DTB_FILE := imx6ull-alientek-emmc.dtb

# ==========================================
# 4. 伪目标声明 (防止与同名文件冲突)
# ==========================================
.PHONY: all driver app dtb clean

# 默认执行：编译全部 (驱动、应用、设备树)
all: driver app dtb

# ==========================================
# 5. 编译规则
# ==========================================

# ------------------------------------------
# 目标 1：编译内核驱动模块
# ------------------------------------------
driver: $(BUILD_DIR) $(TMP_DIR)
	@echo "========================================"
	@echo " [1/3] 正在编译内核驱动 ($(MODULE_NAME).ko)..."
	@echo "========================================"
	# 1.1 精确复制驱动源码到临时目录 (不要复制 app.c 等无关文件)
	cp $(SRC_DIR)/$(MODULE_NAME).c $(TMP_DIR)/
	# 1.2 在临时目录生成一个仅仅给内核看的一行 Makefile
	echo "obj-m := $(MODULE_NAME).o" > $(TMP_DIR)/Makefile
	# 1.3 调用内核构建系统进行编译 (M= 指定临时目录)
	$(MAKE) -C $(KERNELDIR) \
		ARCH=$(ARCH) \
		CROSS_COMPILE=$(CROSS_COMPILE) \
		M=$(TMP_DIR) modules
	# 1.4 只把最终生成的 .ko 移动到 build 目录
	mv -f $(TMP_DIR)/*.ko $(BUILD_DIR)/

# ------------------------------------------
# 目标 2：编译用户空间应用程序
# ------------------------------------------
app: $(BUILD_DIR)
	@echo "========================================"
	@echo " [2/3] 正在编译应用程序 ($(APP_TARGET))..."
	@echo "========================================"
	# 直接使用交叉编译器的 gcc 编译 src 下的应用源码
	$(CROSS_GCC) $(SRC_DIR)/$(APP_SRC) -o $(BUILD_DIR)/$(APP_TARGET)

# ------------------------------------------
# 目标 3：编译设备树
# ------------------------------------------
dtb: $(BUILD_DIR)
	@echo "========================================"
	@echo " [3/3] 正在编译设备树 ($(DTB_FILE))..."
	@echo "========================================"
	# 3.1 预处理：展开源码里的 #include 和宏定义，生成临时文件
	$(CROSS_GCC) -E -nostdinc -undef -D__DTS__ -x assembler-with-cpp \
		-I $(KERNELDIR)/arch/arm/boot/dts \
		-I $(KERNELDIR)/include \
		$(SRC_DIR)/$(DTS_FILE) -o $(BUILD_DIR)/.$(DTB_FILE).pre
	# 3.2 编译：使用 dtc 工具将预处理后的纯文本编译为二进制 dtb
	$(DTC) -I dts -O dtb -o $(BUILD_DIR)/$(DTB_FILE) $(BUILD_DIR)/.$(DTB_FILE).pre
	# 3.3 清理掉刚才产生的临时预处理文件 (.pre)
	rm -f $(BUILD_DIR)/.$(DTB_FILE).pre

# ==========================================
# 6. 辅助规则 (自动创建目录)
# ==========================================
$(BUILD_DIR) $(TMP_DIR):
	@mkdir -p $@

# ==========================================
# 7. 清理规则
# ==========================================
clean:
	@echo "清理编译产物和临时文件..."
	# 彻底删除 build 目录和 .tmp 目录
	rm -rf $(BUILD_DIR) $(TMP_DIR)
	@echo "清理完成！"