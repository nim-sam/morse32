# morse32: wiring

Two B-L4S5I-IOT01A boards: one **TX board** (Morse key in, ultrasound out) and one
**RX board** (ultrasound in, decoded text out). Pick the role at build time with
`DEVICE_MODE` (see `Core/Src/main.c`):

```bash
make C_DEFS="-DUSE_HAL_DRIVER -DSTM32L4S5xx -DARM_MATH_CM4 -DDEVICE_MODE=TX_MODE"   # TX board
make C_DEFS="-DUSE_HAL_DRIVER -DSTM32L4S5xx -DARM_MATH_CM4 -DDEVICE_MODE=RX_MODE"   # RX board (default)
```

Pin names below are the board's Arduino header labels (D = digital, A = analog), with
the MCU pin in brackets.

## TX board

| External device | Device pin | Board pin |
|---|---|---|
| Ultrasonic sensor (HC-SR04, **receiver removed**) | VCC | 5V |
| | GND | GND |
| | Trig | **D2** (PD14) |
| | Echo | not connected |
| Speaker (through an amplifier or a powered speaker module) | Signal in | **D7** (PA4, DAC1 OUT1) |
| | GND | GND |

The Morse key is the board's **blue user button** (PC13), so no wiring is needed.
To use an external key instead, see `Core/Src/main.c` above `HAL_GPIO_EXTI_Callback`.

The DAC pin can't drive a bare speaker directly. Feed it into an amplifier or a
powered speaker module.

## RX board

| External device | Device pin | Board pin |
|---|---|---|
| Ultrasonic sensor (HC-SR04, **transmitter removed**) | VCC | 5V |
| | GND | GND |
| | Trig | **A5** (PC0) |
| | Echo | **D9** (PA15, TIM2 CH1 input capture) |

The decoded text is printed over the ST-LINK USB virtual COM port
(USART1, 115200 baud). No wiring is needed beyond the USB cable.

## On-board, no wiring needed (both boards)

| Function | MCU pin |
|---|---|
| Morse key: blue user button | PC13 |
| Feedback LED: LED2 (green), on while the tone plays | PB14 |
| UART log: ST-LINK virtual COM port | PB6 (TX), PB7 (RX) |

## Notes

- Power the RX board up while nobody is keying on the TX board. At boot it measures
  its sensor's "no signal" timeout, and stray bursts can upset that measurement.
- The Arduino-header names come from the code comments (`Core/Inc/main.h`) and the
  board's pinout. If you move a signal, change it in CubeMX (`morse32.ioc`) and in
  `Core/Inc/main.h`, then update this table.
