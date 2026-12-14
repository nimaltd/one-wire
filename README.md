# 🔗 ow

[![CI](https://github.com/nimaltd/ow/actions/workflows/ci.yml/badge.svg)](https://github.com/nimaltd/ow/actions/workflows/ci.yml)
[![Stars](https://img.shields.io/github/stars/nimaltd/ow?style=social)](https://github.com/nimaltd/ow)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue)](LICENSE.md)

A 1-Wire bus master for any GPIO pin, written in C for the STM32 HAL.

Find the devices on the bus, then send them commands and read their answers, each with one call. A timer interrupt moves the bits, so your code is free while the bus works. It works on any STM32 family, bare metal or with FreeRTOS or ThreadX.

---

## ✨ What you get

- Any GPIO pin, or two of them for a bus behind an isolator
- `ow_search()` finds every device on the bus, any number of them, or only one
  family, and checks each ROM code by its CRC
- `ow_xfer()` sends a command to one device or to all of them, with as many bytes
  to write and to read as you like, straight from and into your own buffers
- Blocking or not, per call. `ow_xfer()` and `ow_search()` return once done.
  `ow_xfer_nb()` and `ow_search_nb()` return at once, and `ow_process()` tells you
  when the job has ended
- No configuration file. There is nothing to set: no limits, no modes, no timings
- A shorted line, a device that is missing, a damaged code and a timer that does
  not run each have their own error, and every call ends in time
- FreeRTOS, through CMSIS-RTOS v1 or v2, and ThreadX, by way of
  [osal](https://github.com/nimaltd/osal): threads take turns on the bus, and the
  other threads run while one waits
- Small: about 2.2 KB of flash, and 92 bytes of RAM for each bus
- Unit tested on every commit against a model of the bus, and run on a real
  DS18B20

---

## 🔌 Supported devices

Every 1-Wire device at standard speed, for example:

| Device | What it is | Family code |
|---|---|---|
| DS18B20 | Temperature sensor | `0x28` |
| DS18S20 | Temperature sensor | `0x10` |
| DS1990A | iButton, a serial number | `0x01` |
| DS2413 | Two switches | `0x3A` |
| DS2431 | 1 Kbit EEPROM | `0x2D` |
| DS2408 | Eight switches | `0x29` |

Three things are not there. Overdrive speed, whose bits are too short for an interrupt. The strong pull up that a device without a supply of its own needs while it converts or writes, so give a DS18B20 its supply on VDD. And the alarm search, `0xEC`.

---

## 📁 Layout

```
src/    ow.h, ow.c, ow_version.h
test/   host unit tests, run on a PC
```

Installed into a project, the code keeps its `src/` folder, with the README, changelog and licence files around it. There is no `test/`: the section below about the tests refers to this repository, not to an installed copy.

`ow_version.h` is for code that needs to know the version: `#if OW_VERSION >= OW_VERSION_OF(2, 0, 0)`, or `OW_VERSION_STRING` to print it.

---

## ⚙️ Installing it

[libNIMA](https://github.com/nimaltd/libNIMA) copies the library into your project and adds it to your CMake, STM32CubeIDE, Keil, IAR or Makefile project for you. Your project file is backed up first. It also checks that a timer is enabled in your CubeMX project, and says so if it is not.

Get it once per machine from [its releases page](https://github.com/nimaltd/libNIMA/releases/latest): the installer for Windows, macOS or Linux, which puts the `libnima` command on your PATH as well.

Then, from the root of your STM32 project:

```bash
libnima nimaltd/ow
```

ow waits and locks through [osal](https://github.com/nimaltd/osal), so libNIMA puts osal in first, and asks for its folder like any library. If another library already brought osal into your project, that copy is kept and nothing is asked.

### From a downloaded zip

Downloaded this repository with **Code**, **Download ZIP**? Give libNIMA the zip in place of `nimaltd/ow`, with no need to unpack it:

```bash
libnima D:/Downloads/ow-main.zip
```

Only the files the library needs are copied into your project, and the zip is left alone. An unpacked folder works the same way. On a machine with no internet, give it the osal zip as well, `libnima D:/Downloads/ow-main.zip D:/Downloads/osal-main.zip`, so it does not try to fetch osal. [libNIMA's README](https://github.com/nimaltd/libNIMA#using-it) has every option, and how to install on a machine with no internet at all.

### Updating, and pinning a version

Run the same command again, and the code is replaced. osal is updated only when ow needs a newer one, and your setting in `osal_config.h` is kept.

By default you get the newest code on `main`. To hold a project on one version, add `--ref` with a commit:

```bash
libnima nimaltd/ow --ref 0000000
```

### Or copy the files in by hand

1. Copy `src/ow.h` and `src/ow_version.h` into your project's `Core/Inc`
2. Copy `src/ow.c` into your project's `Core/Src`
3. Copy every header in the `src` folder of [osal](https://github.com/nimaltd/osal) into `Core/Inc`

### Or add the whole repository to a CMake build

If you keep this repository as a submodule rather than installing it:

```cmake
add_subdirectory(osal)     # ow needs it, and links it for you
add_subdirectory(ow)
target_link_libraries(${CMAKE_PROJECT_NAME} nimaltd::ow)

# ow is a static library, so it does not inherit your application's include
# paths and defines, and ow.h needs main.h and the HAL. A CubeMX project
# keeps them on the stm32cubemx target.
target_link_libraries(ow PRIVATE stm32cubemx)
```

The first `target_link_libraries` has no `PRIVATE` on purpose. CubeMX links your application without one, and CMake refuses to mix the two forms on one target. The RTOS setting comes from `osal/src/osal_config.h`, beside `osal.h`.

`libnima` avoids all of this: it writes an INTERFACE target instead, whose sources compile as part of your own target and inherit everything it has.

---

## 🔧 CubeMX setup

### The pin

Any GPIO pin, set to:

- **GPIO mode**: Output Open Drain
- **GPIO output level**: High
- **Pull-up/Pull-down**: No pull, with a 4.7k resistor from the line to the supply

The pull up inside the STM32 is about 40k. That can do for one device on a few centimetres of wire, but not for more.

### The timer

Any timer, one for each bus:

- **Clock Source**: Internal Clock. On TIM6, TIM7, TIM14, TIM16 and TIM17, tick **Activated**
- **Prescaler**: the timer's clock in MHz, minus 1, so that it counts microseconds. The clock is in the **Clock Configuration** tab, as **APB1 Timer clocks** or **APB2 Timer clocks**
- **NVIC Settings**: enable the timer's update interrupt, or its global interrupt

| Timer clock | Prescaler |
|---|---|
| 48 MHz | `48-1` |
| 72 MHz | `72-1` |
| 170 MHz | `170-1` |
| 250 MHz | `250-1` |

Everything else stays as it is. ow sets the period itself, and it needs no "Register Callback" setting.

### The interrupt

CubeMX writes the interrupt handler, and the HAL calls `HAL_TIM_PeriodElapsedCallback()` from it. Hand it on to ow:

```c
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim == &htim3)
    {
        ow_irq(&bus);
    }
}
```

If `main.c` has that function already, which it does when a timer runs the HAL's tick, add the `if` in its user code block.

---

## 🚀 Getting started

This finds the one DS18B20 on the bus and reads its temperature:

```c
#include "ow.h"

ow_t     bus;
ow_rom_t sensor;
float    temperature;

int main(void)
{
    size_t  found = 0;
    uint8_t data[9];

    /* ... HAL init, MX_GPIO_Init(), MX_TIM3_Init() ... */

    ow_init(&bus, &htim3, GPIOA, GPIO_PIN_8);

    while (found == 0)                      /* again, if a bit was damaged on the way */
    {
        ow_search(&bus, 0x28, &sensor, 1, &found);
    }

    while (1)
    {
        if (ow_xfer(&bus, &sensor, 0x44, NULL, 0, NULL, 0) == OW_ERR_NONE)      /* convert */
        {
            HAL_Delay(750);

            if ((ow_xfer(&bus, &sensor, 0xBE, NULL, 0, data, 9) == OW_ERR_NONE) /* read */
                && (ow_crc8(data, 9) == 0))
            {
                temperature = (int16_t)(data[0] | (data[1] << 8)) / 16.0f;
            }
        }
    }
}
```

Every call returns `OW_ERR_NONE` when it worked, which is 0. So check for it by name: `if (ow_xfer(...))` would mean "if it failed".

For this sensor there is a library of its own, [ds18b20](https://github.com/nimaltd/ds18b20), which does all of that with one call. This is how to talk to any device.

ow knows the bus and not the devices: the commands, `0x44` and `0xBE` here, and what the bytes mean are in each device's datasheet. Most devices end their answer with a CRC. Over the data and that byte together, `ow_crc8()` gives 0 when nothing was damaged.

### One transfer

```c
ow_err_t ow_xfer(ow_t *handle, const ow_rom_t *rom, uint8_t command,
                 const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len);
```

It resets the bus, names the device, sends `command`, then the `tx_len` bytes of `tx`, and then reads `rx_len` bytes into `rx`. Leave out what a command does not need with `NULL` and `0`. To set a DS18B20 to 9 bits, for example, write its three settings bytes:

```c
const uint8_t settings[3] = { 75, 0, 0x1F };

ow_xfer(&bus, &sensor, 0x4E, settings, sizeof(settings), NULL, 0);
```

With `NULL` in place of `rom`, the command goes to every device at once. With one device on the bus that saves the search, and 5 ms on every transfer. With several it is how to start all of them converting together, but reading that way would have them all answer at once.

### Finding the devices

```c
ow_rom_t roms[8];
size_t   found = 0;

ow_err_t err = ow_search(&bus, 0, roms, 8, &found);
```

Look at `err` as well as at `found`. One damaged bit ends a search, with `OW_ERR_CRC` for one, and `roms` then holds only the devices found before it. Search again, or the rest are missing for as long as your program runs.

`found` says how many of `roms` are filled in, also after an error. Each code is 8 bytes: the family, six bytes of serial number, and a CRC, which the search has checked. The codes come in the same order every time, as long as the same devices are there.

The second argument is a family code, `0x28` for the DS18B20, and the search then goes past every other device without spending time on it. `0` finds all of them. When no device of that family is there, but others are, the search ends with `OW_ERR_NONE` and a `found` of 0.

A bus with more devices than `roms` has room for gives `OW_ERR_FULL`, and `roms` holds the first of them.

A device keeps its code for life, so a product with a fixed set of sensors can search once and keep the codes, for example with [ee](https://github.com/nimaltd/ee).

### Jobs: the `_nb` calls

A bit takes 70 microseconds, so reading a DS18B20 takes 13 ms, and a search 16 ms for each device. `ow_xfer()` and `ow_search()` return once that is done. With an RTOS your other threads run meanwhile. Without one, a main loop that must keep running wants the `_nb` calls. They take the same arguments, start the job and return at once, and the timer interrupt does the rest:

- `ow_process()` returns at once: `true` while the job runs, `false` once it has ended
- `ow_wait()` waits until it has ended, and returns how it ended. Called once `ow_process()` has said `false`, it returns at once

```c
case STATE_READ:
    if (ow_xfer_nb(&bus, &sensor, 0xBE, NULL, 0, data, sizeof(data)) != OW_ERR_BUSY)
    {
        state = STATE_READING;
    }
    break;

case STATE_READING:
    if (!ow_process(&bus))
    {
        state = (ow_wait(&bus) == OW_ERR_NONE) ? STATE_READY : STATE_FAILED;
    }
    break;
```

The job needs nobody's help to go on: come back after 100 ms and it ended long ago. Until `ow_process()` or `ow_wait()` has said so, the buffers must stay where they are, so do not use a local array of a function that returns. Any other call on that bus gets `OW_ERR_BUSY` and leaves the job alone.

`OW_ERR_BUSY` from a `_nb` call has to be looked at there and then, as above. It means that the job on the bus is somebody else's, the one of another device for example, and nothing of yours was started. `ow_process()` and `ow_wait()` would tell you how that other job ended, and your buffer would hold what it held before. So stay where you are and try again.

Any other error can wait: `ow_wait()` also reports a `_nb` call that was refused for a shorted line, so checking there is enough.

### Two pins, for an isolated bus

An optocoupler or a digital isolator has one direction, so such a bus has a pin that drives the line and another that reads it:

```c
const ow_pin_t tx = { GPIOB, GPIO_PIN_0, false };
const ow_pin_t rx = { GPIOB, GPIO_PIN_1, true };

ow_init_dual(&bus, &htim3, &tx, &rx);
```

The last field is `true` when the circuit inverts: the pin is high while the bus is low. Set `tx` to an output, push pull or open drain as the circuit needs, at the level that leaves the bus high, and `rx` to an input. The delays of both directions together must stay under 5 microseconds, so a digital isolator or a fast optocoupler will do, and a PC817 will not.

### With an RTOS

Set `OSAL_RTOS` in your `osal_config.h`:

| Value | For |
|---|---|
| `OSAL_RTOS_NONE` | Bare metal, no RTOS |
| `OSAL_RTOS_CMSIS_V1` | FreeRTOS through CMSIS-RTOS v1, `cmsis_os.h` |
| `OSAL_RTOS_CMSIS_V2` | FreeRTOS through CMSIS-RTOS v2, `cmsis_os2.h` |
| `OSAL_RTOS_THREADX` | ThreadX, `tx_api.h` |

`ow_xfer()` and `ow_search()` are then safe from any number of threads: each bus has a mutex, and the calls take turns. While one waits, it sleeps a tick at a time and your other threads run.

Start the RTOS first. With one set, call every function but `ow_irq()` from a thread, `ow_init()` included, and never from `main()` before the kernel starts.

A job started with a `_nb` call belongs to the thread that started it, so ask `ow_process()` and `ow_wait()` from there. A call from another thread while the job runs gets `OW_ERR_BUSY` at once, rather than waiting. Keep the `_nb` calls of one bus to one thread.

---

## ⏱️ What it costs the rest of your program

The timer interrupt runs once or twice for each bit. Reading a DS18B20 is 212 interrupts in 13 ms. On a Cortex-M0 at 48 MHz each takes 14 microseconds on average, a quarter of the CPU for those 13 ms, and nothing in between. At 8 MHz it still works, but each takes 49 microseconds, more than half of the CPU, and the same read takes 18 ms.

**Interrupts are off for 13 microseconds** in each bit that reads or sends a 1. A device wants its line read within 15 microseconds, and one interrupt in between would turn the bit over. So an interrupt of yours may start up to 13 microseconds late. That is no trouble for most, but a UART above 500 kbaud that takes each byte in an interrupt can lose one: use DMA for it, or its FIFO.

**The other way round**, your interrupts may hold the timer's up for 20 microseconds, and every device still works by its datasheet. More than that makes bits longer than the datasheet allows, which most devices put up with. Give the timer a high priority if you have long interrupts. `ow_irq()` calls nothing of the RTOS, so it may be above `configMAX_SYSCALL_INTERRUPT_PRIORITY` as well.

---

## 🧰 API

| Function | What it does |
|---|---|
| `ow_err_t ow_init(ow_t *handle, TIM_HandleTypeDef *htim, GPIO_TypeDef *port, uint16_t pin)` | Set up a bus on one pin. Takes half a millisecond. Call it once per bus |
| `ow_err_t ow_init_dual(ow_t *handle, TIM_HandleTypeDef *htim, const ow_pin_t *tx, const ow_pin_t *rx)` | The same with a pin that drives and a pin that reads |
| `void ow_irq(ow_t *handle)` | Move the bus on. Call it from the timer's interrupt |
| `ow_err_t ow_xfer(ow_t *handle, const ow_rom_t *rom, uint8_t command, const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len)` | Send a command and `tx_len` bytes, then read `rx_len` bytes |
| `ow_err_t ow_search(ow_t *handle, uint8_t family, ow_rom_t *roms, size_t max, size_t *found)` | Find the devices on the bus |
| `ow_err_t ow_xfer_nb(...)` | `ow_xfer()` as a job: start it and return at once |
| `ow_err_t ow_search_nb(...)` | `ow_search()` as a job: start it and return at once |
| `bool ow_process(ow_t *handle)` | `true` while the job runs. Returns at once |
| `ow_err_t ow_wait(ow_t *handle)` | Wait until the job has ended, and return how it ended |
| `uint8_t ow_crc8(const uint8_t *data, size_t len)` | The CRC of 1-Wire. 0 over data and its CRC byte |

| Error | Means |
|---|---|
| `OW_ERR_NONE` | Done, or from a `_nb` call, started |
| `OW_ERR_INVALID` | A handle that `ow_init()` has not set up |
| `OW_ERR_BUS` | The line is low when it should be high: shorted, or no pull up |
| `OW_ERR_NO_DEVICE` | No device answered the reset, or one left during a search |
| `OW_ERR_CRC` | A search read a damaged ROM code. Search again |
| `OW_ERR_FULL` | More devices than `roms` has room for. It holds the first ones |
| `OW_ERR_TIMEOUT` | The timer's interrupt does not come |
| `OW_ERR_MUTEX` | The RTOS could not create the mutex, usually a heap that is too small, or refused it, as from an interrupt |
| `OW_ERR_BUSY` | A job started with a `_nb` call still runs. Nothing was sent |

Only `ow_irq()` and `ow_crc8()` may be called from an interrupt.

A `NULL` pointer is a bug in the calling code, so it is not returned as an error: `assert_param()` stops at it, the way the HAL does. That needs **Enable Full Assert** in CubeMX (Project Manager, Code Generator), which defines `USE_FULL_ASSERT`. Turn it on while developing, and a `NULL` lands in `assert_failed()` with the file and line. Without it, nothing checks.

---

## 🧪 Running the tests

The tests run on your PC, not on hardware. The timer, the pin, the line and the devices on it are a model that keeps to the times of the datasheets, and it judges every pulse ow makes. Devices answer at the early end of what they may and at the late end, interrupts come late at random, the line is shorted, devices leave, and other threads get in at the worst moment. You need cmake and any C compiler, nothing else: [Unity](https://github.com/ThrowTheSwitch/Unity) is vendored into `test/unity/`, so there is nothing to install.

One command does everything:

```bash
python test/run_tests.py
```

It configures, builds and runs the suite, then tells you plainly whether it passed. osal is replaced by a fake the tests control, so a mutex the RTOS refuses is tested with no RTOS at all. The RTOS side itself is osal's, and osal's own tests cover it. Add `--clean` to start from an empty build folder.

If you prefer doing it by hand:

```bash
cmake -S . -B build -DOW_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

---

## ⬆️ Coming from version 1

The bus works the same way, on a timer interrupt, but the calls are new:

| Was | Is now |
|---|---|
| `ow_config.h`, with `OW_MAX_DEVICE`, `OW_MAX_DATA_LEN` and the times | Gone. The buffers are your own, of any size |
| `ow_init(&h, &init)` with an `ow_init_t` | `ow_init(&h, &htim, port, pin)` |
| `OW_DUAL_PINS`, `OW_INVERT_RX`, `OW_INVERT_TX` | `ow_init_dual()`, and the `inverted` field of each pin |
| `rom_id_filter` in `ow_init_t` | The `family` argument of `ow_search()` |
| `tim_cb`, and "Register Callback" in CubeMX | `HAL_TIM_PeriodElapsedCallback()`, as [above](#the-interrupt) |
| `ow_callback(&h)` | `ow_irq(&h)` |
| `ow_update_rom_id(&h)` and `ow_devices(&h)` | `ow_search(&h, 0, roms, max, &found)` |
| `ow_xfer(&h, command, tx, tx_len, rx_len)` | `ow_xfer_nb(&h, NULL, command, tx, tx_len, rx, rx_len)` |
| `ow_xfer_by_id(&h, 0, command, ...)` | `ow_xfer_nb(&h, &roms[0], command, ...)` |
| `ow_read_resp(&h, data, len)` | Gone. The bytes are in your `rx` |
| `ow_is_busy(&h)` | `ow_process(&h)` |
| `ow_last_error(&h)` | `ow_wait(&h)`, which returns at once when no job runs |
| `ow_crc(data, len)` | `ow_crc8(data, len)` |
| `done_cb` | Gone. Ask `ow_process()` |
| `OW_ERR_RESET`, `OW_ERR_ROM_ID`, `OW_ERR_LEN` | `OW_ERR_NO_DEVICE`, `OW_ERR_CRC`, and no length is too long |

In version 1 `ow_xfer()` started a transfer and returned. Now it returns once done, so a loop that waited for `ow_is_busy()` after it can go.

Version 1 missed devices on a bus with three or more, and reported another one twice. If your code works around that, it no longer needs to. The [changelog](CHANGELOG.md) lists every fault that is fixed.

---

## 🛠️ Troubleshooting

**`OW_ERR_TIMEOUT`.** The timer's interrupt does not reach ow. Check that the interrupt is enabled in CubeMX, that `HAL_TIM_PeriodElapsedCallback()` calls `ow_irq()` for that timer, and that `main.c` does not have a second version of the callback. A prescaler that is far too big does the same.

**`OW_ERR_NO_DEVICE`, and the device is there.** Check the prescaler first: with `0` the timer runs many times too fast, and no device knows such a reset. Then the wiring and the device's supply.

**`OW_ERR_BUS`.** The line does not go high. The pull up resistor is missing or too weak for the length of the cable, the line touches ground, or the pin is not the one given to `ow_init()`.

**A DS18B20 reads 85 degrees.** That is what it holds after power up, before its first conversion. Either the conversion was not given its 750 ms, or the sensor lost its supply during it. With VDD tied to ground, it takes its power from the line and needs a strong pull up, which ow does not have: connect VDD to the supply.

**The data's CRC is wrong now and then.** Long cables and a pull up that is too weak for them are the usual reason. Try 2.2k, and a capacitor of 100 nF at the device's supply. Then look for an interrupt of your own that runs long.

**`OW_ERR_BUSY`.** A job started with a `_nb` call has not been asked about since it ended. Call `ow_wait()`, or `ow_process()` until it says `false`, before the next call.

---

## 🤝 Contributing

Bug reports and pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for the style rules and how to run the tests. Nothing to sign, just open a pull request.

---

## 💖 Support

I write these libraries in my own time and give them away, because good tools should be easy to get. If this one saved you an afternoon, there are two things that genuinely help:

**⭐ Star the repo.** It costs you one click, it helps other engineers find the library, and it is the main reason I keep going.

**☕ [Buy me a coffee on Ko-fi](https://ko-fi.com/nimaltd).** Any amount is a real motivation to keep writing, documenting and maintaining this work.

[![GitHub](https://img.shields.io/badge/GitHub-Follow-black?style=for-the-badge&logo=github)](https://github.com/NimaLTD)
[![YouTube](https://img.shields.io/badge/YouTube-Subscribe-red?style=for-the-badge&logo=youtube)](https://youtube.com/@nimaltd)
[![Instagram](https://img.shields.io/badge/Instagram-Follow-purple?style=for-the-badge&logo=instagram)](https://instagram.com/github.nimaltd)
[![LinkedIn](https://img.shields.io/badge/LinkedIn-Connect-blue?style=for-the-badge&logo=linkedin)](https://linkedin.com/in/nimaltd)
[![Email](https://img.shields.io/badge/Email-Contact-red?style=for-the-badge&logo=gmail)](mailto:nima.askari@gmail.com)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-orange?style=for-the-badge&logo=ko-fi)](https://ko-fi.com/nimaltd)

---

## 📜 License

Apache License 2.0. See [LICENSE.md](LICENSE.md).

You are free to use this in commercial and closed source products. What the license asks in return is that you keep the copyright notice and pass along the [NOTICE](NOTICE) file, so the credit travels with the code.

The test folder vendors [Unity](https://github.com/ThrowTheSwitch/Unity) under its own MIT license, kept in [test/unity/LICENSE.txt](test/unity/LICENSE.txt). It is only used for testing and is not part of what you flash to a device.
