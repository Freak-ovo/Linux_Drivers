# 11_Linux按键输入实验笔记

> 适用平台：i.MX6ULL / ARM32 / Linux 4.x+
> 核心技术：字符设备驱动 + GPIO 子系统 + 设备树 (DTS)

---

## 1. 硬件原理

- **按键物理特性**：机械按键按下闭合，松开断开。
- **电路逻辑**：一端接 GPIO，一端接 GND。GPIO 需配置**上拉**。
  - **松开**：内部上拉，读到**高电平**（1）。
  - **按下**：接地导通，读到**低电平**（0）。
- **极性处理**：设备树中写 `GPIO_ACTIVE_LOW`，驱动层使用 `gpiod` API 可直接获取逻辑值，无需代码里手动反转。

---

## 2. 设备树 (DTS) 配置

按键驱动需要两处关键配置：**引脚复用（pinctrl）** 和 **设备节点**。

### 2.1 引脚复用（pinctrl）
```dts
&iomuxc {
    pinctrl_key: keygrp {
        fsl,pins = <
            /* 复用为 GPIO1_IO18，0xF080 表示上拉输入 */
            MX6UL_PAD_UART1_CTS_B__GPIO1_IO18 0xF080 
        >;
    };
};
```

### 2.2 设备节点
```dts
/ {
    key {
        compatible = "alientek,key";          /* 必须与驱动 of_match_table 一致 */
        pinctrl-names = "default";
        pinctrl-0 = <&pinctrl_key>;
        key-gpios = <&gpio1 18 GPIO_ACTIVE_LOW>; /* 属性名必须以 -gpios 结尾 */
        status = "okay";
    };
};
```

---

## 3. 核心 API（新旧对比）

GPIO 子系统在演进，新代码**强烈建议使用 `gpiod` 体系**，代码更精简且能自动处理极性。

| 功能 | 旧 API（传统做法） | 新 API（gpiod，推荐） |
|---|---|---|
| 获取 GPIO | `of_get_named_gpio()` | `devm_gpiod_get()` |
| 申请 GPIO | `gpio_request()` | 已包含在 `devm_gpiod_get` 中 |
| 设置方向 | `gpio_direction_input()` | `devm_gpiod_get(..., GPIOD_IN)` |
| 读取电平 | `gpio_get_value()` | `gpiod_get_value()` |
| 释放 GPIO | `gpio_free()` | `devm` 自动释放 / `gpiod_put()` |

> **关键点**：`devm_gpiod_get()` 的 `con_id` 参数是 dts 属性名去掉 `-gpios`。例如 dts 中写 `key-gpios`，API 传 `"key"`。

---

## 4. 驱动逻辑设计

按键是**输入设备**，应用层通过 `read` 获取状态：

1. **Probe 阶段**：
   - 获取 GPIO 描述符（`devm_gpiod_get`）。
   - 配置为输入模式（`GPIOD_IN`）。
2. **Open 阶段**：将设备私有数据挂载到 `filp->private_data`。
3. **Read 阶段**：
   - 读取 GPIO 逻辑值：`gpiod_get_value()`。
   - 返回 1 字节（字符 `'1'` 或 `'0'`，或二进制 `1`/`0`）。
   - `copy_to_user()` 传给用户空间。
4. **Write 阶段**：输入设备通常不支持写，直接返回 `-EPERM`。

---

## 5. 应用层交互 (APP)

最基础的按键 APP 是**轮询**模式：

```c
int fd = open("/dev/key0", O_RDONLY);
char val;
while (1) {
    read(fd, &val, 1);
    if (val == '1' || val == 1) printf("Pressed\n");
    else printf("Released\n");
    usleep(200000); /* 200ms 轮询一次 */
}
```

---

## 6. 进阶：现实中的按键问题

实际产品中，单纯的轮询代码不可用，存在两个致命问题：

### 6.1 按键抖动（Debounce）
- **现象**：机械按键闭合/断开瞬间（5~10ms），电平会快速跳变（抖动），导致一次按下被识别出多次。
- **解决**：
  - 硬件：加 RC 滤波或施密特触发器。
  - 软件：定时器延时消抖（如 10ms 后再次确认电平）。
  - 内核：使用 `input` 子系统自带的消抖机制。

### 6.2 轮询浪费 CPU
- **现象**：APP 一直 `while(1) read`，CPU 空转占用率高。
- **解决**：
  1. **中断驱动 + 阻塞唤醒**：按键按下触发中断（下降沿/双边沿），驱动内用 `wait_event_interruptible` 挂起进程，中断里唤醒。
  2. **Poll 机制**：驱动实现 `.poll` 回调，APP 用 `select/poll/epoll` 监听，有事件才读。
  3. **Input 子系统**：标准按键最终都要走 `input` 子系统（上报 `EV_KEY`），对接 Linux 输入设备框架。

---

## 7. 常见避坑指南

1. **`compatible` 不匹配**：`probe` 函数根本不执行，`dmesg` 无打印。
2. **`con_id` 与 dts 不一致**：`devm_gpiod_get(dev, "key", ...)` 找不到 `key-gpios`。
3. **忘记配置 pinctrl**：引脚还是默认功能（如 UART），读不到电平。
4. **极性搞反**：如果按下读到 1，松开读到 0，检查 dts 是否漏了 `GPIO_ACTIVE_LOW`。
5. **未上拉**：如果引脚悬空，读到的值会乱跳，必须依靠内部上拉或外部上拉。
6. **dts 语法错误**：引脚宏拼写错误（如 `MX6UL` 写成 `MUX6UL`，`__` 写成 `_`）会导致 dtc 编译失败。