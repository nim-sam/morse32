# Development setup

## Build

The project is a Makefile project (CubeMX toolchain = Makefile), so it builds
the same from any editor:

```sh
make -j          # output: build/morse32.elf, .hex, .bin
```

Our own sources live in subfolders of `Core/Src` (`Bluetooth/`, `Decoder/`,
...) and are added to the Makefile with a wildcard line **outside** the
generated `C_SOURCES` list, so regenerating from CubeMX doesn't drop them:

```makefile
C_SOURCES += $(wildcard Core/Src/Bluetooth/*.c)
```

Headers are included relative to `Core/Inc`, e.g. `#include "Bluetooth/ble_morse.h"`.

## STM32CubeIDE

CubeIDE builds the project by running `make`. It doesn't offer an MCU selector
for Makefile projects, so the target is set by hand. This is already committed:

- `.cproject`: MCU `STM32L4S5VITx`, board `B-L4S5I-IOT01A`
- `.project`: `MCUProjectNature`

To debug, create a debug configuration of type **STM32 C/C++ Application**
(not "C/C++ Application"), program `build/morse32.elf`, ST-LINK GDB server, SWD.
