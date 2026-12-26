# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [2.0.0] - 2026-12-14

Written anew. The [README](README.md) lists every old call with its new one, under
"Coming from version 1".

### Changed

- **Every call changed.** Code written for version 1 will not compile until it is
  updated.
- **No configuration file.** `ow_config.h` is gone, with its largest number of
  devices and of bytes. The ROM codes and the data go into your own arrays, of any
  size, and the times are right for every device as they are.
- `ow_xfer()` and `ow_search()` return once done. `ow_xfer_nb()` and
  `ow_search_nb()` start a job and return at once, as everything did in version 1,
  and `ow_process()` says `OW_ERR_BUSY` until it has ended, then how.
- A device is named by its ROM code rather than by its place in a list, and `NULL`
  means every device.
- Two pins for an isolated bus are a call, `ow_init_dual()`, and no longer a
  setting for the whole project.
- The timer is connected with a line in `HAL_TIM_PeriodElapsedCallback()`. CubeMX's
  "Register Callback" and "a pair of .c/.h files per peripheral" are not needed.
- Everything in an `ow_t` is the library's own, and is in its member `priv` now.
- The licence is Apache 2.0. It was GPL or commercial.
- **The `CMakeLists.txt` at the top is for your project only**, an INTERFACE
  target like the one libnima writes, so `add_subdirectory()` and one
  `target_link_libraries()` are enough. Delete the
  `target_link_libraries(ow PRIVATE stm32cubemx)` line the README asked for
  before. The host tests moved to a CMake project of their own, in `test/`.

### Added

- Any number of threads may use one bus, with FreeRTOS or ThreadX, through
  [osal](https://github.com/nimaltd/osal).
- A search for one family only. It goes past every other device at once.
- `OW_ERR_FULL` when there are more devices than the array holds, `OW_ERR_CRC` for
  a ROM code that arrived damaged, `OW_ERR_TIMEOUT` when the timer's interrupt does
  not come, and `OW_ERR_BUS` for a line that is shorted while it is used.
- Unit tests over a model of the bus, with CI on every commit.
- `libnima.yml`, so [libNIMA](https://github.com/nimaltd/libNIMA) can install it.

### Fixed

- **A search with three or more devices missed some and reported another one
  twice** ([issue 2](https://github.com/nimaltd/one-wire/issues/2)). It forgot which way
  it had gone as soon as it had found a device.
- With `OW_MAX_DEVICE` at 1, reading the ROM code failed for a device that was fine.
  Its CRC was compared with the wrong byte.
- A call made while another transfer ran was refused, but stopped that transfer as
  well.
- The bus could stay busy for ever, when another interrupt came at the moment a
  transfer started.
- An interrupt more than 10 us late could stop the bus for 65 ms, or for over an
  hour on a 32 bit timer.
- A device that answers the reset early and briefly, as the datasheet allows, was
  not seen.
- Bits were read 20 us after their start. A device need not hold them for longer
  than 15.
- A line shorted during a transfer read as zeros, which pass the CRC.
- `OW_INVERT_TX` worked the wrong way round.
- A damaged ROM code in a search was dropped without a word.

## [1.0.0] - 2025-10-04

The first version.
