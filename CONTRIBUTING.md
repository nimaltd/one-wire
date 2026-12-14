# Contributing

Thanks for wanting to help. Bug reports, fixes and new features are all welcome.
There is no contributor agreement to sign: under section 5 of the Apache Licence
2.0, anything you submit for inclusion is covered by the project's own licence.

## Reporting a bug

Open an issue and include the STM32 you are using, the devices on the bus, the
pull up resistor and the length of the cable, the timer's clock and its
prescaler, the RTOS set in your `osal_config.h`, the error value you got back,
and the smallest piece of code that shows the problem. A picture of the line from
a logic analyser helps more than anything. A failing test is even better, see
below.

## Making a change

1. Add or update a test in `test/test_ow.c` that fails before your change and
   passes after it. `test/bus_model.c` is a model of the timer, the pins, the line
   and the devices on it, and it judges every pulse by the datasheets, so most of
   what can go wrong on a bus can be tested without hardware. osal is a fake in
   `test/fake/osal.h`, implemented in the test file, so a test can refuse the
   mutex, or let another thread in at a moment of its choice. If a change cannot
   be covered by a test, say why in the pull request.
2. Run the tests:

   ```bash
   python test/run_tests.py
   ```

   There is one build, since ow has no settings, and none per RTOS: ow reaches the
   RTOS only through osal, and osal's own tests cover each one.

3. Match the existing code style. The short version: 4 spaces and no tabs, Allman
   braces, `snake_case`, every file scope name prefixed with `ow_`, a Doxygen
   block on every public function, section banners at 103 columns, and comments
   in plain 7-bit ASCII with no em dashes. A `.clang-format` in the project root
   handles the mechanical parts:

   ```bash
   clang-format -i src/ow.c src/ow.h
   ```

4. Keep vendor code out of the library. `src/ow.h` includes only the standard
   headers, `main.h` for the HAL's types, and `osal.h` for the mutex and the
   waits. Nothing RTOS specific belongs in ow: it goes in osal. That is what lets
   the tests replace all of them on a PC.

A change to a time, or to what runs with the interrupts off, should also be tried
on a real device, and the pull request should say on which.

## What CI checks

Every pull request runs two jobs, and both must be green:

- the full test suite on Ubuntu, with `-Wall -Wextra -Wpedantic -Werror -Wundef`
- a cross compile of `src/ow.c` for Cortex-M0+, M4, M7 and M33 with the same
  warning settings, against the real osal, for each RTOS

Warnings are errors, so a build that warns will not merge.

## Questions

Open an issue, or reach me at nima.askari@gmail.com.
