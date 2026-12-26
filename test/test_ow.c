/**
 * @file        test_ow.c
 * @brief       Host unit tests for ow, over a model of a 1-Wire bus.
 *
 * @author      Nima Askari (NimaLTD)
 * @website     https://nimaltd.com
 * @email       nima.askari@gmail.com
 * @github      https://www.github.com/nimaltd
 *
 * @copyright   (c) 2026 Nima Askari (NimaLTD)
 *              SPDX-License-Identifier: Apache-2.0
 *              See LICENSE.md in the project root for the full license text.
 *
 * @note        bus_model.c plays the timer, the pins, the line and the
 *              devices, which keep to the times of the datasheets. A referee in
 *              it judges every pulse ow makes, and tearDown() fails a test
 *              that broke a rule, left a mutex locked, the interrupts off or
 *              the line low. osal is a fake the tests control.
 */

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <setjmp.h>
#include <string.h>

#include "bus_model.h"
#include "ow.h"
#include "unity.h"

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

#define US(x)               ((uint64_t)(x) * 1000U)
#define MS(x)               ((uint64_t)(x) * 1000000U)

#define DS18B20             0x28U
#define DS2408              0x29U

#define CONVERT             0x44U

/* Every call that takes a pointer, each tried with a NULL. */
#define NULL_CALLS          17

/*
 * ****************************************************************************************************
 * Global variables
 * ****************************************************************************************************
*/

static ow_t       ow;
static ow_rom_t   roms[BUS_MAX_DEVICES];
static size_t     found;

/* The fake osal. */
static int        locked;
static int        locks;
static osal_err_t create_answer;
static osal_err_t lock_answer;
static uint32_t   lock_timeout;
static uint64_t   pause_ns;
static int        pauses;
static void       (*at_pause)(void);

/* What a hook did. */
static ow_err_t   hook_result;
static uint8_t    hook_rx[4];
static uint32_t   hook_slot;
static uint32_t   hook_pass;
static uint32_t   hook_leaving; /* One bit for each device. */

/* Where a failed assert_param() goes. */
static jmp_buf    assert_jump;
static bool       assert_expected;

/*
 * ****************************************************************************************************
 * The fake osal, and the rest of the stub HAL
 * ****************************************************************************************************
*/

void osal_pause(void)
{
    pauses++;

    if (at_pause != NULL)
    {
        at_pause();
    }

    bus_run_ns(pause_ns);

    if (at_pause != NULL)
    {
        at_pause();
    }
}

osal_err_t osal_mutex_create(osal_mutex_t *mutex)
{
    TEST_ASSERT_EQUAL_PTR(&ow.priv.mutex, mutex);

    return create_answer;
}

osal_err_t osal_mutex_lock(osal_mutex_t *mutex, uint32_t timeout_ms)
{
    TEST_ASSERT_EQUAL_PTR(&ow.priv.mutex, mutex);
    locks++;
    lock_timeout = timeout_ms;

    if (lock_answer == OSAL_ERR_NONE)
    {
        locked++;
    }

    return lock_answer;
}

void osal_mutex_unlock(osal_mutex_t *mutex)
{
    TEST_ASSERT_EQUAL_PTR(&ow.priv.mutex, mutex);
    locked--;
}

void assert_failed(uint8_t *file, uint32_t line)
{
    (void)file;
    (void)line;

    if (assert_expected)
    {
        longjmp(assert_jump, 1);
    }

    TEST_FAIL_MESSAGE("an assert_param() failed");
}

/*
 * ****************************************************************************************************
 * Helpers
 * ****************************************************************************************************
*/

static void handler(void)
{
    ow_irq(&ow);
}

void setUp(void)
{
    bus_reset();
    bus.handler = handler;

    /* A handle on a thread's stack starts as whatever was there. */
    (void)memset(&ow, 0xA5, sizeof(ow));
    (void)memset(roms, 0, sizeof(roms));
    (void)memset(hook_rx, 0, sizeof(hook_rx));
    found           = 99U;
    locked          = 0;
    locks           = 0;
    create_answer   = OSAL_ERR_NONE;
    lock_answer     = OSAL_ERR_NONE;
    lock_timeout    = 0U;
    pause_ns        = MS(1);
    pauses          = 0;
    at_pause        = NULL;
    hook_result     = OW_ERR_NONE;
    hook_slot       = 0U;
    hook_pass       = 0U;
    hook_leaving    = 0U;
    assert_expected = false;

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_init(&ow, &bus_htim, &bus_port_a, GPIO_PIN_5));
}

void tearDown(void)
{
    /* Anything still on its way gets to land. */
    bus.shorted = false;
    bus_run_ns(MS(2));

    TEST_ASSERT_NULL_MESSAGE(bus.fault, bus.fault);
    TEST_ASSERT_EQUAL_MESSAGE(0, locked, "the mutex was left locked");
    TEST_ASSERT_EQUAL_MESSAGE(0U, __get_PRIMASK(), "the interrupts were left off");
    TEST_ASSERT_FALSE_MESSAGE(bus_line_low(), "the line was left low");
    TEST_ASSERT_NOT_EQUAL_MESSAGE(OW_ERR_BUSY, ow_process(&ow), "a job was left running");
}

/* What a caller with nothing else to do writes: ask until the job has ended. */
static ow_err_t finish_job(void)
{
    ow_err_t err = ow_process(&ow);

    while (err == OW_ERR_BUSY)
    {
        osal_pause();
        err = ow_process(&ow);
    }

    return err;
}

/* The ROM code of a device, in ow's form. */
static ow_rom_t rom_of(const bus_device_t *dev)
{
    ow_rom_t rom;

    (void)memcpy(&rom, dev->rom, sizeof(rom));

    return rom;
}

/* Every device of the family, 0 for any, is in roms once, and nothing else is. */
static void assert_all_found(uint8_t family)
{
    size_t expected = 0U;

    for (size_t i = 0U; i < bus.devices; i++)
    {
        if ((family == 0U) || (bus.device[i].rom[0] == family))
        {
            size_t seen = 0U;

            expected++;

            for (size_t k = 0U; k < found; k++)
            {
                seen += (memcmp(&roms[k], bus.device[i].rom, 8U) == 0) ? 1U : 0U;
            }

            TEST_ASSERT_EQUAL_MESSAGE(1U, seen, "a device is missing, or there twice");
        }
    }

    TEST_ASSERT_EQUAL(expected, found);
}

/*
 * ****************************************************************************************************
 * Reading and writing
 * ****************************************************************************************************
*/

static void test_read_from_one_device_by_its_rom(void)
{
    uint8_t  rx[9] = { 0U };
    ow_rom_t rom;

    (void)bus_add(DS18B20, 0x111111U);
    rom = rom_of(bus_add(DS18B20, 0x222222U));

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, &rom, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[1].memory, rx, sizeof(rx));
    TEST_ASSERT_EQUAL(1U, bus.resets);

    /* The ROM command, the code, the command and nine bytes: nothing more. */
    TEST_ASSERT_EQUAL((1U + 8U + 1U + 9U) * 8U, bus.slots);
}

static void test_read_without_a_rom(void)
{
    uint8_t rx[9] = { 0U };

    (void)bus_add(DS18B20, 0x123456U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
    TEST_ASSERT_EQUAL((1U + 1U + 9U) * 8U, bus.slots);
}

static void test_write_reaches_only_the_device_named(void)
{
    static const uint8_t tx[3] = { 0x4BU, 0x46U, 0x7FU };
    ow_rom_t             rom;

    rom = rom_of(bus_add(DS18B20, 0xA5U));
    (void)bus_add(DS18B20, 0x5AU);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, &rom, BUS_WRITE_MEMORY, tx, sizeof(tx), NULL, 0U));
    TEST_ASSERT_EQUAL(3U, bus.device[0].written);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tx, bus.device[0].memory, sizeof(tx));
    TEST_ASSERT_EQUAL(0U, bus.device[1].written);
}

static void test_write_without_a_rom_reaches_every_device(void)
{
    static const uint8_t tx[2] = { 0x00U, 0xFFU };

    (void)bus_add(DS18B20, 1U);
    (void)bus_add(DS18B20, 2U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_WRITE_MEMORY, tx, sizeof(tx), NULL, 0U));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tx, bus.device[0].memory, sizeof(tx));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tx, bus.device[1].memory, sizeof(tx));
}

static void test_command_alone(void)
{
    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL(2U * 8U, bus.slots);
}

static void test_write_then_read_in_one_call(void)
{
    /* What is read here nobody sends, so it is all ones. What matters is that it
       comes after the two bytes sent. */
    static const uint8_t tx[2] = { 0x12U, 0x34U };
    uint8_t              rx[3] = { 0U };

    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_WRITE_MEMORY, tx, sizeof(tx), rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tx, bus.device[0].memory, sizeof(tx));
    TEST_ASSERT_EACH_EQUAL_HEX8(0xFFU, rx, sizeof(rx));
    TEST_ASSERT_EQUAL((2U + 2U + 3U) * 8U, bus.slots);
}

static void test_more_bytes_than_a_byte_can_count(void)
{
    static uint8_t rx[BUS_MEMORY];
    static uint8_t tx[BUS_MEMORY];

    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));

    for (size_t i = 0U; i < sizeof(tx); i++)
    {
        tx[i] = (uint8_t)(i ^ 0x5AU);
    }

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_WRITE_MEMORY, tx, sizeof(tx), NULL, 0U));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tx, bus.device[0].memory, sizeof(tx));
}

static void test_only_the_bytes_asked_for_are_written(void)
{
    uint8_t rx[4] = { 0xEEU, 0xEEU, 0xEEU, 0xEEU };

    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, &rx[1], 2U));
    TEST_ASSERT_EQUAL_HEX8(0xEEU, rx[0]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, &rx[1], 2U);
    TEST_ASSERT_EQUAL_HEX8(0xEEU, rx[3]);
}

/*
 * ****************************************************************************************************
 * Times
 * ****************************************************************************************************
*/

/* Every mix of the earliest and the latest a datasheet allows, with interrupts
   that come late by a random time up to jitter_ns. */
static void check_all_times(uint32_t jitter_ns, uint32_t rounds)
{
    (void)bus_add(DS18B20, 0x0F0F0F0F0F0FU);
    (void)bus_add(DS18B20, 0xF0F0F0F0F0F0U);
    (void)bus_add(DS2408, 0x123456789ABCU);

    bus.jitter_ns = jitter_ns;

    for (uint32_t round = 0U; round < rounds; round++)
    {
        uint8_t  rx[9] = { 0U };
        uint8_t  tx[3];
        ow_rom_t rom   = rom_of(&bus.device[round % 3U]);

        for (size_t i = 0U; i < bus.devices; i++)
        {
            bus_device_t *dev = &bus.device[i];

            dev->presence_after = (bus_random(2U) != 0U) ? 60U : 15U;
            dev->presence_for   = (bus_random(2U) != 0U) ? 240U : 60U;
            dev->sample_at      = (bus_random(2U) != 0U) ? 59U : 15U;
            dev->hold_0         = (bus_random(2U) != 0U) ? 60U : 15U;
        }

        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
        assert_all_found(0U);

        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, &rom, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
        TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[round % 3U].memory, rx, sizeof(rx));

        for (size_t i = 0U; i < sizeof(tx); i++)
        {
            tx[i] = (uint8_t)bus_random(256U);
        }

        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, &rom, BUS_WRITE_MEMORY, tx, sizeof(tx), NULL, 0U));
        TEST_ASSERT_EQUAL_HEX8_ARRAY(tx, bus.device[round % 3U].memory, sizeof(tx));
    }
}

static void test_early_and_late_devices(void)
{
    check_all_times(0U, 20U);
}

static void test_interrupts_up_to_18_us_late(void)
{
    check_all_times(18000U, 60U);
}

static void test_one_device_alone_at_each_end(void)
{
    /* Alone, so no other device covers for its answer to the reset. */
    (void)bus_add(DS18B20, 0x77U);

    for (uint32_t late = 0U; late < 2U; late++)
    {
        bus_set_times(late != 0U);

        for (bus.latency_ns = 0U; bus.latency_ns <= 19000U; bus.latency_ns += 1000U)
        {
            TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, 1U, &found));
            assert_all_found(0U);
        }
    }
}

static void test_slow_cpu(void)
{
    /* About what a Cortex-M0 at 8 MHz needs to look at the counter once. */
    bus.read_ns = 1200U;
    check_all_times(5000U, 10U);
}

static void test_slow_line(void)
{
    /* A long cable: 8 us from let go to high. */
    bus.rise_ns = 8000U;
    check_all_times(2000U, 10U);
}

static void test_how_long_a_job_takes(void)
{
    uint64_t start = bus.now_ns;
    uint64_t took  = 0U;

    (void)bus_add(DS18B20, 1U);
    bus.latency_ns = 0U;

    /* 0xCC and 0x44 hold six ones and ten zeros. */
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));

    while (ow_process(&ow) == OW_ERR_BUSY)
    {
        bus_run_ns(1000U);
    }

    took = bus.now_ns - start;
    TEST_ASSERT_GREATER_OR_EQUAL_UINT64(US(500 + 40 + 40 + 410 + (6 * 70) + (10 * (65 + 10))), took);
    TEST_ASSERT_LESS_THAN_UINT64(US(500 + 40 + 40 + 410 + (6 * 70) + (10 * (65 + 10)) + 50), took);
}

static void test_interrupts_are_off_for_13_us_at_most(void)
{
    uint8_t rx[9];

    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_LESS_OR_EQUAL_UINT64(US(13) + bus.read_ns, bus.masked_max_ns);
    TEST_ASSERT_GREATER_THAN_UINT64(US(10), bus.masked_max_ns);
}

static void test_a_handler_held_up_for_long_is_only_slow(void)
{
    /* 70 us between the timer and its handler, longer than a slot. The pulses
       come out too long for the book, so the referee looks away. Every slot
       still runs once, and nothing hangs. */
    uint64_t start = bus.now_ns;

    bus.lenient    = true;
    bus.latency_ns = 70000U;
    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL(2U * 8U, bus.slots);

    /* 4.3 ms on the bus, and up to 1 more until the pause ends. */
    TEST_ASSERT_LESS_THAN_UINT64(MS(5) + US(500), bus.now_ns - start);
}

/*
 * ****************************************************************************************************
 * Searching
 * ****************************************************************************************************
*/

static void test_search_finds_one(void)
{
    (void)bus_add(DS18B20, 0xABCDEFU);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    assert_all_found(0U);
    TEST_ASSERT_EQUAL_HEX8(DS18B20, roms[0].family);
    TEST_ASSERT_EQUAL_HEX8(0xEFU, roms[0].serial[0]);
    TEST_ASSERT_EQUAL_HEX8(bus.device[0].rom[7], roms[0].crc);
}

static void test_search_takes_every_branch(void)
{
    /* Two forks one after the other, four devices. Version 1 found two: it
       forgot the first fork once it had been past it. */
    for (uint64_t i = 0U; i < 4U; i++)
    {
        (void)bus_add(DS18B20, i);
    }

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    assert_all_found(0U);
}

static void test_search_remembers_its_way(void)
{
    /* Issue 2: one DS18B20 and two DS2408. The two DS2408 part behind the fork
       where the DS18B20 left, so to come back to the second the search has to
       take that fork the same way again. Version 1 had wiped the way, and
       gave the DS18B20 twice and one DS2408. */
    (void)bus_add(DS18B20, 0x10U);
    (void)bus_add(DS2408, 0x01U);
    (void)bus_add(DS2408, 0x03U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    assert_all_found(0U);
}

static void test_search_finds_any_set_of_devices(void)
{
    for (uint32_t round = 0U; round < 40U; round++)
    {
        uint32_t count = 1U + bus_random(BUS_MAX_DEVICES - 4U);

        bus.devices = 0U;

        while (bus.devices < count)
        {
            /* Few bits that differ give many forks close together. */
            uint64_t mask   = ((round % 2U) == 0U) ? 0x1FU : 0x0000FFFFFFFFFFFFU;
            uint64_t number = ((uint64_t)bus_random(0xFFFFFFFFU) << 16U) ^ bus_random(0xFFFFFFFFU);
            uint8_t  family = (uint8_t)(DS18B20 + bus_random(3U));
            bool     twice  = false;

            (void)bus_add(family, number & mask);

            for (size_t i = 0U; (i + 1U) < bus.devices; i++)
            {
                twice = twice || (memcmp(bus.device[i].rom, bus.device[bus.devices - 1U].rom, 8U) == 0);
            }

            bus.devices -= twice ? 1U : 0U;
        }

        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
        assert_all_found(0U);

        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, DS2408, roms, BUS_MAX_DEVICES, &found));
        assert_all_found(DS2408);
    }
}

static void test_search_for_one_family(void)
{
    (void)bus_add(DS18B20, 1U);
    (void)bus_add(DS2408, 2U);
    (void)bus_add(DS18B20, 3U);
    (void)bus_add(0x01U, 4U);
    (void)bus_add(0xFFU, 5U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, DS18B20, roms, BUS_MAX_DEVICES, &found));
    assert_all_found(DS18B20);

    /* One pass for each, and none spent on the others. */
    TEST_ASSERT_EQUAL(2U, bus.resets);
}

static void test_search_for_a_family_that_is_not_there(void)
{
    (void)bus_add(DS18B20, 1U);
    (void)bus_add(DS18B20, 2U);

    /* One whose first bit already differs, and one that differs in its last. */
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, DS2408, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(0U, found);

    found = 99U;
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, DS18B20 | 0x80U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(0U, found);

    /* And one that has a 0 where every device has a 1. */
    found = 99U;
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0x08U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(0U, found);
}

static void test_search_with_an_array_that_fits_exactly(void)
{
    (void)bus_add(DS18B20, 1U);
    (void)bus_add(DS18B20, 2U);
    (void)bus_add(DS18B20, 3U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, 3U, &found));
    assert_all_found(0U);
}

static void test_search_says_when_the_array_is_full(void)
{
    (void)bus_add(DS18B20, 1U);
    (void)bus_add(DS18B20, 2U);
    (void)bus_add(DS18B20, 3U);

    TEST_ASSERT_EQUAL(OW_ERR_FULL, ow_search(&ow, 0U, roms, 2U, &found));
    TEST_ASSERT_EQUAL(2U, found);
    TEST_ASSERT_TRUE(memcmp(&roms[0], &roms[1], 8U) != 0);

    /* Nothing is written past the end. */
    TEST_ASSERT_EQUAL_HEX8(0U, roms[2].family);
}

static void test_search_again_starts_afresh(void)
{
    (void)bus_add(DS18B20, 1U);
    (void)bus_add(DS18B20, 2U);
    (void)bus_add(DS18B20, 7U);

    /* Stopped half way, with forks left over. */
    TEST_ASSERT_EQUAL(OW_ERR_FULL, ow_search(&ow, 0U, roms, 1U, &found));
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    assert_all_found(0U);
}

static void damage_slot(uint32_t slot)
{
    /* Something pulls the line low through one slot of the second pass. */
    bus.shorted = (bus.resets == 2U) && (slot == hook_slot);
}

static void test_search_finds_out_about_a_damaged_bit(void)
{
    uint32_t damaged = 0U;

    (void)bus_add(DS18B20, 0x00FF00U);
    (void)bus_add(DS18B20, 0x00FF01U);
    bus.lenient = true;

    /* One slot after another in which the device sends its bit. A bit that is 0
       anyway takes no harm. */
    for (uint32_t bit = 12U; bit < 64U; bit++)
    {
        ow_err_t err = OW_ERR_NONE;

        bus.resets     = 0U;
        hook_slot      = 8U + (bit * 3U);
        bus.every_slot = damage_slot;
        err            = ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found);
        bus.every_slot = NULL;
        bus.shorted    = false;

        if (err == OW_ERR_NONE)
        {
            assert_all_found(0U);
        }
        else
        {
            /* The first device is still good. */
            damaged++;
            TEST_ASSERT_EQUAL(1U, found);
            TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].rom, &roms[0], 8U);
            TEST_ASSERT_TRUE((err == OW_ERR_CRC) || (err == OW_ERR_NO_DEVICE));
        }
    }

    TEST_ASSERT_GREATER_THAN(5U, damaged);
}

static void test_search_after_a_damaged_one_starts_afresh(void)
{
    (void)bus_add(DS18B20, 0x00FF00U);
    (void)bus_add(DS18B20, 0x00FF01U);

    /* Bit 20 of the second pass, a 1 that comes through as a 0, so this search
       ends with a fork noted. */
    bus.lenient    = true;
    hook_slot      = 8U + (20U * 3U);
    bus.every_slot = damage_slot;
    (void)ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found);
    bus.every_slot    = NULL;
    bus.shorted       = false;
    ow.priv.next_fork = 9U;

    /* One device is left, and it is found once. */
    bus.device[1].gone = true;
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(1U, found);
}

static void leave_at_slot(uint32_t slot)
{
    if (slot == 100U)
    {
        bus.device[0].gone = true;
    }
}

static void test_search_says_when_the_last_device_leaves(void)
{
    (void)bus_add(DS18B20, 1U);
    bus.every_slot = leave_at_slot;

    TEST_ASSERT_EQUAL(OW_ERR_NO_DEVICE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(0U, found);
}

static void leave_in_pass(uint32_t slot)
{
    if ((bus.resets == hook_pass) && (slot == hook_slot))
    {
        for (size_t i = 0U; i < bus.devices; i++)
        {
            bus.device[i].gone = (((hook_leaving >> i) & 1U) != 0U);
        }
    }
}

/* Search a full bus, which some devices leave in a pass, 1 for the first, at a slot of it. */
static ow_err_t search_while_leaving(uint32_t pass, uint32_t slot, uint32_t leaving)
{
    ow_err_t err = OW_ERR_NONE;

    for (size_t i = 0U; i < bus.devices; i++)
    {
        bus.device[i].gone = false;
    }

    bus.resets     = 0U;
    hook_pass      = pass;
    hook_slot      = slot;
    hook_leaving   = leaving;
    bus.every_slot = leave_in_pass;
    err            = ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found);
    bus.every_slot = NULL;

    return err;
}

static void test_search_says_when_a_device_leaves_between_two_passes(void)
{
    (void)bus_add(DS18B20, 0U);
    (void)bus_add(DS18B20, 1U);

    /* The one the second pass comes back for. The first is there once. */
    TEST_ASSERT_EQUAL(OW_ERR_NO_DEVICE, search_while_leaving(2U, 1U, 2U));
    TEST_ASSERT_EQUAL(1U, found);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].rom, &roms[0], 8U);

    /* The one found already, which keeps nobody from finding the other. */
    TEST_ASSERT_EQUAL(OW_ERR_NONE, search_while_leaving(2U, 1U, 1U));
    assert_all_found(0U);
}

static void test_search_never_finds_a_device_twice(void)
{
    /* In the command, at each of the two forks, and behind them. */
    static const uint32_t slots[5] = { 1U, 32U, 34U, 36U, 150U };

    for (uint64_t i = 0U; i < 4U; i++)
    {
        (void)bus_add(DS18B20, i);
    }

    /* Every set of devices that leaves one at least, in every pass. */
    for (uint32_t i = 0U; i < (15U * 4U * 5U); i++)
    {
        uint32_t leaving = i % 15U;
        ow_err_t err     = search_while_leaving(1U + ((i / 15U) % 4U), slots[i / 60U], leaving);

        for (size_t k = 0U; k < bus.devices; k++)
        {
            size_t seen = 0U;

            for (size_t n = 0U; n < found; n++)
            {
                seen += (memcmp(&roms[n], bus.device[k].rom, 8U) == 0) ? 1U : 0U;
            }

            TEST_ASSERT_LESS_OR_EQUAL_MESSAGE(1U, seen, "a device is there twice");

            /* With no error, every one that stayed is there. */
            TEST_ASSERT_TRUE_MESSAGE((err != OW_ERR_NONE) || (seen == 1U) || (((leaving >> k) & 1U) != 0U),
                                     "a device is missing without an error");
        }
    }
}

static void test_search_says_when_two_devices_behind_one_fork_leave(void)
{
    /* The last pass went to the far side of the first fork and left one there to
       come back for. With both gone, that fork leads to the near side only. */
    (void)bus_add(DS18B20, 0U);
    (void)bus_add(DS18B20, 1U);
    (void)bus_add(DS18B20, 3U);

    TEST_ASSERT_EQUAL(OW_ERR_NO_DEVICE, search_while_leaving(3U, 1U, 6U));
    TEST_ASSERT_EQUAL(2U, found);
}

static void test_search_for_a_family_says_when_the_rest_of_it_leaves(void)
{
    (void)bus_add(DS18B20, 1U);
    (void)bus_add(DS18B20, 2U);
    (void)bus_add(DS2408, 3U);

    /* The second pass finds none of the family, but the first has promised one. */
    bus.resets     = 0U;
    hook_pass      = 2U;
    hook_slot      = 1U;
    hook_leaving   = 3U;
    bus.every_slot = leave_in_pass;
    TEST_ASSERT_EQUAL(OW_ERR_NO_DEVICE, ow_search(&ow, DS18B20, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(1U, found);
}

/*
 * ****************************************************************************************************
 * Errors
 * ****************************************************************************************************
*/

static void test_no_device(void)
{
    uint8_t rx[2] = { 0x11U, 0x22U };

    TEST_ASSERT_EQUAL(OW_ERR_NO_DEVICE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8(0x11U, rx[0]);
    TEST_ASSERT_EQUAL(0U, bus.slots);

    TEST_ASSERT_EQUAL(OW_ERR_NO_DEVICE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(0U, found);
}

static void test_shorted_before_the_call(void)
{
    (void)bus_add(DS18B20, 1U);
    bus.shorted = true;
    bus_run_ns(US(1));

    TEST_ASSERT_EQUAL(OW_ERR_BUS, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    bus_run_ns(MS(2));
    TEST_ASSERT_EQUAL(0U, bus.resets);

    /* The job never ran, and the next one may. */
    bus.shorted = false;
    bus_run_ns(MS(1));
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
}

static void test_shorted_during_the_reset_is_not_a_device(void)
{
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    bus_run_ns(US(300));
    bus.shorted = true;
    TEST_ASSERT_EQUAL(OW_ERR_BUS, finish_job());
}

static void short_at_slot(uint32_t slot)
{
    bus.shorted = bus.shorted || (slot == hook_slot);
}

static void test_shorted_while_sending(void)
{
    static const uint8_t tx[1] = { 0xFFU };

    (void)bus_add(DS18B20, 1U);
    bus.every_slot = short_at_slot;
    hook_slot      = 18U;

    TEST_ASSERT_EQUAL(OW_ERR_BUS, ow_xfer(&ow, NULL, BUS_WRITE_MEMORY, tx, sizeof(tx), NULL, 0U));

    /* Seen in the very slot it happened in. */
    TEST_ASSERT_EQUAL(19U, bus.slots);
}

static void test_shorted_while_reading_is_not_data(void)
{
    uint8_t rx[9];

    /* A shorted line reads as zeros, and nine zeros pass the CRC. */
    (void)bus_add(DS18B20, 1U);
    bus.every_slot = short_at_slot;
    hook_slot      = 16U;

    TEST_ASSERT_EQUAL(OW_ERR_BUS, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8(0U, ow_crc8(rx, sizeof(rx)));
}

static void test_shorted_during_a_search_finds_nothing(void)
{
    (void)bus_add(DS18B20, 1U);
    bus.every_slot = short_at_slot;
    hook_slot      = 8U;

    TEST_ASSERT_EQUAL(OW_ERR_BUS, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(0U, found);
}

static void test_timeout_when_the_interrupt_never_comes(void)
{
    uint8_t  rx[9];
    uint64_t start = bus.now_ns;

    (void)bus_add(DS18B20, 1U);
    bus.nvic_on = false;
    bus.lenient = true;

    TEST_ASSERT_EQUAL(OW_ERR_TIMEOUT, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));

    /* 10 ms, and 2 for each of the 19 bytes there can be. */
    TEST_ASSERT_GREATER_THAN_UINT64(MS(48), bus.now_ns - start);
    TEST_ASSERT_LESS_THAN_UINT64(MS(51), bus.now_ns - start);
    bus_run_ns(US(5));
    TEST_ASSERT_FALSE(bus_line_low());

    /* The old request, still in the NVIC, does not disturb the next job, once
       the devices have answered the long low this one ended in. */
    bus_run_ns(US(500));
    bus.nvic_on = true;
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
}

static void test_a_search_of_a_full_bus_fits_in_its_time(void)
{
    for (uint64_t i = 0U; i < BUS_MAX_DEVICES; i++)
    {
        (void)bus_add(DS18B20, i * 0x010305U);
    }

    bus_set_times(true);
    bus.jitter_ns = 15000U;

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    assert_all_found(0U);
}

static void test_a_timer_that_runs_too_fast_does_not_hang(void)
{
    /* CubeMX's prescaler left at 0 on a 170 MHz clock: everything is 170 times
       too fast, and the counter runs out between two looks at it. */
    (void)bus_add(DS18B20, 1U);
    bus.lenient    = true;
    bus.tick_ns    = 6U;
    bus.read_ns    = 600U;
    bus.latency_ns = 200U;
    bus.rise_ns    = 0U;

    TEST_ASSERT_EQUAL(OW_ERR_NO_DEVICE, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));

    /* With something that looks like an answer the slots run too, and those are
       the ones that wait with the interrupts off. */
    ow.priv.present = true;
    ow.priv.step    = 6U;
    ow_irq(&ow);
    bus_run_ns(MS(1));
    (void)ow_process(&ow);
}

static void test_a_timer_that_runs_too_slow_times_out(void)
{
    (void)bus_add(DS18B20, 1U);
    bus.lenient = true;
    bus.tick_ns = 200000U;

    TEST_ASSERT_EQUAL(OW_ERR_TIMEOUT, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
}

static void test_mutex_errors(void)
{
    lock_answer = OSAL_ERR_MUTEX;
    TEST_ASSERT_EQUAL(OW_ERR_MUTEX, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL(HAL_MAX_DELAY, lock_timeout);
    lock_timeout = 0U;
    TEST_ASSERT_EQUAL(OW_ERR_MUTEX, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(HAL_MAX_DELAY, lock_timeout);

    /* A refused call leaves everything alone. */
    bus_run_ns(MS(1));
    TEST_ASSERT_EQUAL(0U, bus.resets);
    TEST_ASSERT_EQUAL(99U, found);
}

static void test_a_handle_that_is_not_set_up(void)
{
    create_answer = OSAL_ERR_MUTEX;
    TEST_ASSERT_EQUAL(OW_ERR_MUTEX, ow_init(&ow, &bus_htim, &bus_port_a, GPIO_PIN_5));

    TEST_ASSERT_EQUAL(OW_ERR_INVALID, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL(OW_ERR_INVALID, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(0, locks);

    /* ow_process() after a refused start says the same. */
    TEST_ASSERT_EQUAL(OW_ERR_INVALID, ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL(OW_ERR_INVALID, finish_job());
    ow.priv.result = OW_ERR_NONE;
    TEST_ASSERT_EQUAL(OW_ERR_INVALID, ow_search_nb(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(OW_ERR_INVALID, finish_job());
}

/*
 * ****************************************************************************************************
 * Jobs
 * ****************************************************************************************************
*/

static void test_nb_returns_at_once_and_the_timer_does_the_rest(void)
{
    uint8_t  rx[9]  = { 0U };
    uint64_t start  = bus.now_ns;
    int      rounds = 0;

    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_LESS_THAN_UINT64(US(5), bus.now_ns - start);
    TEST_ASSERT_EQUAL(0, locks);

    while (ow_process(&ow) == OW_ERR_BUSY)
    {
        bus_run_ns(US(100));
        rounds++;
    }

    /* 11 bytes and a reset: 7 ms. */
    TEST_ASSERT_GREATER_THAN(60, rounds);
    TEST_ASSERT_LESS_THAN(90, rounds);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));

    /* And it stays ended, and says how as often as it is asked. */
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_process(&ow));
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_process(&ow));
    TEST_ASSERT_EQUAL(0, pauses);
}

static void test_process_reports_how_a_job_ended(void)
{
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL(OW_ERR_BUSY, ow_process(&ow));
    TEST_ASSERT_EQUAL(OW_ERR_NO_DEVICE, finish_job());

    /* Asked once, long after it ended. */
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search_nb(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    bus_run_ns(MS(3));
    TEST_ASSERT_EQUAL(OW_ERR_NO_DEVICE, ow_process(&ow));

    /* One refused at once as well. */
    bus.shorted = true;
    bus_run_ns(US(1));
    ow.priv.result = OW_ERR_NONE;
    TEST_ASSERT_EQUAL(OW_ERR_BUS, ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL(OW_ERR_BUS, ow_process(&ow));
}

static void test_search_nb(void)
{
    (void)bus_add(DS18B20, 1U);
    (void)bus_add(DS2408, 2U);
    (void)bus_add(DS2408, 3U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search_nb(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(0U, found);
    TEST_ASSERT_EQUAL(OW_ERR_BUSY, ow_process(&ow));
    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
    assert_all_found(0U);
}

static void test_a_call_during_a_job_is_refused_and_leaves_it_alone(void)
{
    uint8_t rx[9]  = { 0U };
    uint8_t rx2[1] = { 0x77U };

    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    bus_run_ns(MS(3));

    TEST_ASSERT_EQUAL(OW_ERR_BUSY, ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, rx2, sizeof(rx2)));
    TEST_ASSERT_EQUAL(OW_ERR_BUSY, ow_search_nb(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(OW_ERR_BUSY, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, rx2, sizeof(rx2)));
    TEST_ASSERT_EQUAL(OW_ERR_BUSY, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(99U, found);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
    TEST_ASSERT_EQUAL_HEX8(0x77U, rx2[0]);
    TEST_ASSERT_EQUAL(1U, bus.resets);
}

static void test_a_job_holds_the_bus_until_it_is_asked_about(void)
{
    uint8_t rx[2];

    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    bus_run_ns(MS(20));
    TEST_ASSERT_EQUAL(OW_ERR_BUSY, ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
}

static void test_asked_late_is_not_a_timeout(void)
{
    uint8_t rx[2];

    /* The thread that waits gets the CPU back after half a second. */
    (void)bus_add(DS18B20, 1U);
    pause_ns = MS(500);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
}

static void test_the_tick_may_wrap_round(void)
{
    uint8_t rx[9];

    /* 49.7 days less 3 ms. */
    (void)bus_add(DS18B20, 1U);
    bus.lenient = true;
    bus.now_ns  = (uint64_t)0xFFFFFFFCU * 1000000U;
    bus_run_ns(US(10));

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_LESS_THAN(10U, HAL_GetTick());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
}

static void end_then_start_at_once(ow_err_t expected)
{
    uint32_t held = 0U;

    /* Asked every 200 ns, so the next job starts the moment this one ends. What
       got in the way lets go after 50 us. */
    while (ow_process(&ow) == OW_ERR_BUSY)
    {
        bus_run_ns(200U);
        held       += bus.shorted ? 1U : 0U;
        bus.shorted = bus.shorted && (held < 250U);
    }

    TEST_ASSERT_EQUAL(expected, finish_job());
    bus.every_slot = NULL;
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    assert_all_found(0U);
}

static void pull_at_slot_18(uint32_t slot)
{
    bus.shorted = (slot == 18U);
}

static void test_a_job_that_ends_early_leaves_the_bus_free(void)
{
    static const uint8_t tx[1] = { 0xFFU };

    /* Found on a real DS18B20: a search for a family that is not there ends in
       the middle of a slot, and the sensor was still sending its 0. The next job
       took that for a shorted line. */
    (void)bus_add(DS18B20, 1U);
    bus_set_times(true);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search_nb(&ow, 0x10U, roms, BUS_MAX_DEVICES, &found));
    end_then_start_at_once(OW_ERR_NONE);

    /* One that something got in the way of, for one slot. */
    bus.every_slot = pull_at_slot_18;
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, BUS_WRITE_MEMORY, tx, sizeof(tx), NULL, 0U));
    end_then_start_at_once(OW_ERR_BUS);

    /* And those that end on their own. */
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, hook_rx, sizeof(hook_rx)));
    end_then_start_at_once(OW_ERR_NONE);
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search_nb(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    end_then_start_at_once(OW_ERR_NONE);
}

static void test_irq_with_no_job_does_nothing(void)
{
    (void)bus_add(DS18B20, 1U);

    ow_irq(&ow);
    bus_run_ns(MS(2));
    TEST_ASSERT_EQUAL(0U, bus.resets);
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_process(&ow));

    /* After one has ended, but before it was asked about. */
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    bus_run_ns(MS(10));
    ow_irq(&ow);
    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
    TEST_ASSERT_EQUAL(1U, bus.resets);
}

/*
 * ****************************************************************************************************
 * Threads
 * ****************************************************************************************************
*/

static void check_locked(void)
{
    TEST_ASSERT_EQUAL(1, locked);
}

static void test_the_mutex_is_held_for_the_whole_call(void)
{
    (void)bus_add(DS18B20, 1U);
    at_pause = check_locked;

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    TEST_ASSERT_EQUAL(0, locked);
    TEST_ASSERT_EQUAL(1, locks);
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    TEST_ASSERT_EQUAL(2, locks);
}

static void other_thread_polls(void)
{
    /* The loop of a thread that runs jobs of its own on the same bus. */
    if (ow_process(&ow) != OW_ERR_BUSY)
    {
        hook_result = ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U);
    }
}

static void test_another_thread_that_polls_does_not_take_the_result(void)
{
    uint8_t rx[9];

    (void)bus_add(DS18B20, 1U);
    at_pause    = other_thread_polls;
    hook_result = OW_ERR_INVALID;

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    assert_all_found(0U);

    /* It never got in, and does now. */
    TEST_ASSERT_EQUAL(OW_ERR_INVALID, hook_result);
    at_pause = NULL;
    other_thread_polls();
    TEST_ASSERT_EQUAL(OW_ERR_NONE, hook_result);
    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
}

static void other_thread_starts(void)
{
    hook_result = ow_xfer_nb(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, hook_rx, sizeof(hook_rx));
}

static void test_a_job_of_another_thread_is_refused_during_a_call(void)
{
    uint8_t rx[9];

    /* It tries at every pause, also once the job has ended unseen. */
    (void)bus_add(DS18B20, 1U);
    at_pause = other_thread_starts;

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL(OW_ERR_BUSY, hook_result);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
    TEST_ASSERT_EQUAL(1U, bus.resets);
}

static void test_two_threads_that_start_at_once(void)
{
    uint8_t rx[2] = { 0x77U, 0x77U };

    /* The other thread gets in just before this one takes the bus. One of them
       has it, and the other is told. */
    (void)bus_add(DS18B20, 1U);
    bus.before_mask = other_thread_starts;

    TEST_ASSERT_EQUAL(OW_ERR_BUSY, ow_xfer_nb(&ow, NULL, CONVERT, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL(OW_ERR_NONE, hook_result);
    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, hook_rx, sizeof(hook_rx));
    TEST_ASSERT_EQUAL_HEX8(0x77U, rx[0]);
}

static void lose_the_cpu_now(void)
{
    bus_run_ns(MS(100));
}

static void lose_the_cpu_next(void)
{
    /* Between taking the bus and starting the job. */
    bus.before_mask = lose_the_cpu_now;
}

static void test_losing_the_cpu_while_starting_is_not_a_timeout(void)
{
    uint8_t rx[9];

    (void)bus_add(DS18B20, 1U);
    bus.before_mask = lose_the_cpu_next;

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
    TEST_ASSERT_GREATER_THAN_UINT64(MS(100), bus.now_ns);
}

static void lose_the_cpu_if_it_can(void)
{
    if (__get_PRIMASK() == 0U)
    {
        bus_run_ns(MS(100));
    }
}

static void test_losing_the_cpu_after_the_clock_was_read(void)
{
    uint8_t rx[9];

    (void)bus_add(DS18B20, 1U);
    bus.at_tick = lose_the_cpu_if_it_can;

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
}

static void other_thread_asks_now(void)
{
    hook_result = ow_process(&ow);
}

static void other_thread_asks_next(void)
{
    /* While this one fills its job in. */
    bus.before_mask = other_thread_asks_now;
}

static void test_asking_while_another_thread_starts(void)
{
    uint8_t rx[2];

    (void)bus_add(DS18B20, 1U);
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, NULL, CONVERT, NULL, 0U, NULL, 0U));
    bus_run_ns(MS(200));

    /* The last job's time is long over, and this one has not started. */
    bus.before_mask = other_thread_asks_next;
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    TEST_ASSERT_EQUAL(OW_ERR_BUSY, hook_result);
    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
}

static void other_thread_starts_later(void)
{
    bus_run_ns(MS(5));
    other_thread_starts();
}

static void test_a_job_that_starts_while_this_thread_asks(void)
{
    /* The tick has moved on since this thread set out to look at the job, and
       the job is younger than that look. It is not overdue. */
    (void)bus_add(DS18B20, 1U);
    bus.before_mask = other_thread_starts_later;

    TEST_ASSERT_EQUAL(OW_ERR_BUSY, ow_process(&ow));
    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, hook_rx, sizeof(hook_rx));
}

static void let_it_end(void)
{
    bus.nvic_on = true;
    bus_run_ns(MS(20));
}

static void test_a_job_that_ends_just_before_it_is_given_up(void)
{
    uint8_t rx[2];

    /* Held up past its time, it ends between the look at the clock and the
       interrupts going off. It worked, so that is the answer. */
    (void)bus_add(DS18B20, 1U);
    bus.lenient = true;

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer_nb(&ow, NULL, BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
    bus_run_ns(US(700));
    bus.nvic_on = false;
    bus_run_ns(MS(100));
    bus.before_mask = let_it_end;

    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
    TEST_ASSERT_EQUAL_HEX8_ARRAY(bus.device[0].memory, rx, sizeof(rx));
}

/*
 * ****************************************************************************************************
 * Wiring
 * ****************************************************************************************************
*/

static void test_two_pins_each_way_round(void)
{
    for (uint32_t way = 0U; way < 4U; way++)
    {
        uint8_t        rx[9]  = { 0U };
        const ow_pin_t tx_pin = { &bus_port_b, GPIO_PIN_15, (way & 1U) != 0U };
        const ow_pin_t rx_pin = { &bus_port_a, GPIO_PIN_3, (way & 2U) != 0U };

        bus_reset();
        bus.handler     = handler;
        bus.tx_port     = &bus_port_b;
        bus.tx_pin      = GPIO_PIN_15;
        bus.tx_inverted = tx_pin.inverted;
        bus.rx_pin      = GPIO_PIN_3;
        bus.rx_inverted = rx_pin.inverted;
        (void)bus_add(DS18B20, 1U);
        (void)bus_add(DS18B20, 6U);

        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_init_dual(&ow, &bus_htim, &tx_pin, &rx_pin));
        TEST_ASSERT_FALSE(bus_line_low());
        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
        assert_all_found(0U);
        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_xfer(&ow, &roms[0], BUS_READ_MEMORY, NULL, 0U, rx, sizeof(rx)));
        TEST_ASSERT_EQUAL(0U, bus_port_a.BSRR);
        TEST_ASSERT_NULL_MESSAGE(bus.fault, bus.fault);
    }
}

static void test_the_first_call_after_a_pin_that_started_low(void)
{
    /* As CubeMX starts an open drain pin unless told otherwise. To the devices it
       is a reset, and they answer it once ow_init() lets go. */
    (void)bus_add(DS18B20, 1U);

    for (uint32_t late = 0U; late < 2U; late++)
    {
        bus_set_times(late != 0U);
        bus.lenient    = true;
        bus_port_a.ODR = 0U;
        bus_run_ns(MS(2));
        TEST_ASSERT_TRUE(bus_line_low());

        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_init(&ow, &bus_htim, &bus_port_a, GPIO_PIN_5));
        bus.lenient = false;
        TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
        assert_all_found(0U);
    }
}

static void test_init_with_the_interrupts_off(void)
{
    /* Nothing ow_init() did is left for the first job to trip over. */
    (void)bus_add(DS18B20, 1U);
    __disable_irq();
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_init(&ow, &bus_htim, &bus_port_a, GPIO_PIN_5));
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search_nb(&ow, 0U, roms, BUS_MAX_DEVICES, &found));
    __set_PRIMASK(0U);
    bus.masked_max_ns = 0U;
    TEST_ASSERT_EQUAL(OW_ERR_NONE, finish_job());
    assert_all_found(0U);
}

static void test_init_puts_the_timer_right(void)
{
    uint64_t start = bus.now_ns;

    /* Counting down, ARR preloaded and free running, as CubeMX may leave it. */
    bus_htim.Instance->CR1 = TIM_CR1_DIR | TIM_CR1_ARPE | TIM_CR1_CEN;
    bus_htim.Instance->SR  = TIM_FLAG_UPDATE;
    bus_htim.Instance->CNT = 30000U;
    (void)bus_add(DS18B20, 1U);

    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_init(&ow, &bus_htim, &bus_port_a, GPIO_PIN_5));
    TEST_ASSERT_LESS_THAN_UINT64(US(510), bus.now_ns - start);
    TEST_ASSERT_EQUAL(OW_ERR_NONE, ow_search(&ow, 0U, roms, 1U, &found));
    assert_all_found(0U);
}

/*
 * ****************************************************************************************************
 * The rest
 * ****************************************************************************************************
*/

static void test_crc8(void)
{
    /* The example of Maxim's application note 27. */
    static const uint8_t rom[8] = { 0x02U, 0x1CU, 0xB8U, 0x01U, 0x00U, 0x00U, 0x00U, 0xA2U };
    uint8_t              data[32];

    TEST_ASSERT_EQUAL_HEX8(0xA2U, ow_crc8(rom, 7U));
    TEST_ASSERT_EQUAL_HEX8(0x00U, ow_crc8(rom, 8U));
    TEST_ASSERT_EQUAL_HEX8(0x00U, ow_crc8(rom, 0U));

    for (size_t i = 0U; i < sizeof(data); i++)
    {
        data[i] = (uint8_t)bus_random(256U);
        TEST_ASSERT_EQUAL_HEX8(bus_crc8(data, i + 1U), ow_crc8(data, i + 1U));
    }
}

static void test_version(void)
{
    TEST_ASSERT_TRUE(OW_VERSION >= OW_VERSION_OF(2, 0, 0));
    TEST_ASSERT_TRUE(OW_VERSION < OW_VERSION_OF(3, 0, 0));
    TEST_ASSERT_EQUAL('2', OW_VERSION_STRING[0]);
}

static void call_with_null(int which)
{
    static const ow_pin_t pin    = { &bus_port_a, GPIO_PIN_5, false };
    static const ow_pin_t empty  = { NULL, GPIO_PIN_5, false };
    TIM_HandleTypeDef     no_tim = { NULL, { 0U } };
    uint8_t               byte   = 0U;

    switch (which)
    {
        case 0:  (void)ow_init(NULL, &bus_htim, &bus_port_a, GPIO_PIN_5);   break;
        case 1:  (void)ow_init(&ow, NULL, &bus_port_a, GPIO_PIN_5);         break;
        case 2:  (void)ow_init(&ow, &no_tim, &bus_port_a, GPIO_PIN_5);      break;
        case 3:  (void)ow_init(&ow, &bus_htim, NULL, GPIO_PIN_5);           break;
        case 4:  (void)ow_init_dual(&ow, &bus_htim, NULL, &pin);            break;
        case 5:  (void)ow_init_dual(&ow, &bus_htim, &pin, NULL);            break;
        case 6:  (void)ow_init_dual(&ow, &bus_htim, &pin, &empty);          break;
        case 7:  ow_irq(NULL);                                              break;
        case 8:  (void)ow_xfer(NULL, NULL, CONVERT, NULL, 0U, NULL, 0U);    break;
        case 9:  (void)ow_xfer_nb(NULL, NULL, CONVERT, NULL, 0U, NULL, 0U); break;
        case 10: (void)ow_xfer_nb(&ow, NULL, CONVERT, NULL, 1U, &byte, 1U); break;
        case 11: (void)ow_xfer_nb(&ow, NULL, CONVERT, &byte, 1U, NULL, 1U); break;
        case 12: (void)ow_search(NULL, 0U, roms, 1U, &found);               break;
        case 13: (void)ow_search_nb(&ow, 0U, NULL, 1U, &found);             break;
        case 14: (void)ow_search_nb(&ow, 0U, roms, 1U, NULL);               break;
        case 15: (void)ow_search_nb(&ow, 0U, roms, 0U, &found);             break;
        case 16: (void)ow_process(NULL);                                    break;
        default: TEST_FAIL_MESSAGE("no such call");                         break;
    }
}

static void test_null_pointers_are_caught_by_assert(void)
{
    static int which;
    static int caught;

    caught          = 0;
    assert_expected = true;

    for (which = 0; which < NULL_CALLS; which++)
    {
        if (setjmp(assert_jump) == 0)
        {
            call_with_null(which);
        }
        else
        {
            caught++;
        }
    }

    assert_expected = false;
    TEST_ASSERT_EQUAL(NULL_CALLS, caught);
    TEST_ASSERT_EQUAL(0U, bus.resets);
}

/*
 * ****************************************************************************************************
 * Main
 * ****************************************************************************************************
*/

int main(void)
{
    UNITY_BEGIN();

    RUN_TEST(test_read_from_one_device_by_its_rom);
    RUN_TEST(test_read_without_a_rom);
    RUN_TEST(test_write_reaches_only_the_device_named);
    RUN_TEST(test_write_without_a_rom_reaches_every_device);
    RUN_TEST(test_command_alone);
    RUN_TEST(test_write_then_read_in_one_call);
    RUN_TEST(test_more_bytes_than_a_byte_can_count);
    RUN_TEST(test_only_the_bytes_asked_for_are_written);

    RUN_TEST(test_early_and_late_devices);
    RUN_TEST(test_interrupts_up_to_18_us_late);
    RUN_TEST(test_one_device_alone_at_each_end);
    RUN_TEST(test_slow_cpu);
    RUN_TEST(test_slow_line);
    RUN_TEST(test_how_long_a_job_takes);
    RUN_TEST(test_interrupts_are_off_for_13_us_at_most);
    RUN_TEST(test_a_handler_held_up_for_long_is_only_slow);

    RUN_TEST(test_search_finds_one);
    RUN_TEST(test_search_takes_every_branch);
    RUN_TEST(test_search_remembers_its_way);
    RUN_TEST(test_search_finds_any_set_of_devices);
    RUN_TEST(test_search_for_one_family);
    RUN_TEST(test_search_for_a_family_that_is_not_there);
    RUN_TEST(test_search_with_an_array_that_fits_exactly);
    RUN_TEST(test_search_says_when_the_array_is_full);
    RUN_TEST(test_search_again_starts_afresh);
    RUN_TEST(test_search_finds_out_about_a_damaged_bit);
    RUN_TEST(test_search_after_a_damaged_one_starts_afresh);
    RUN_TEST(test_search_says_when_the_last_device_leaves);
    RUN_TEST(test_search_says_when_a_device_leaves_between_two_passes);
    RUN_TEST(test_search_says_when_two_devices_behind_one_fork_leave);
    RUN_TEST(test_search_for_a_family_says_when_the_rest_of_it_leaves);
    RUN_TEST(test_search_never_finds_a_device_twice);

    RUN_TEST(test_no_device);
    RUN_TEST(test_shorted_before_the_call);
    RUN_TEST(test_shorted_during_the_reset_is_not_a_device);
    RUN_TEST(test_shorted_while_sending);
    RUN_TEST(test_shorted_while_reading_is_not_data);
    RUN_TEST(test_shorted_during_a_search_finds_nothing);
    RUN_TEST(test_timeout_when_the_interrupt_never_comes);
    RUN_TEST(test_a_search_of_a_full_bus_fits_in_its_time);
    RUN_TEST(test_a_timer_that_runs_too_fast_does_not_hang);
    RUN_TEST(test_a_timer_that_runs_too_slow_times_out);
    RUN_TEST(test_mutex_errors);
    RUN_TEST(test_a_handle_that_is_not_set_up);

    RUN_TEST(test_nb_returns_at_once_and_the_timer_does_the_rest);
    RUN_TEST(test_process_reports_how_a_job_ended);
    RUN_TEST(test_search_nb);
    RUN_TEST(test_a_call_during_a_job_is_refused_and_leaves_it_alone);
    RUN_TEST(test_a_job_holds_the_bus_until_it_is_asked_about);
    RUN_TEST(test_asked_late_is_not_a_timeout);
    RUN_TEST(test_the_tick_may_wrap_round);
    RUN_TEST(test_a_job_that_ends_early_leaves_the_bus_free);
    RUN_TEST(test_irq_with_no_job_does_nothing);

    RUN_TEST(test_the_mutex_is_held_for_the_whole_call);
    RUN_TEST(test_another_thread_that_polls_does_not_take_the_result);
    RUN_TEST(test_a_job_of_another_thread_is_refused_during_a_call);
    RUN_TEST(test_two_threads_that_start_at_once);
    RUN_TEST(test_losing_the_cpu_while_starting_is_not_a_timeout);
    RUN_TEST(test_losing_the_cpu_after_the_clock_was_read);
    RUN_TEST(test_asking_while_another_thread_starts);
    RUN_TEST(test_a_job_that_starts_while_this_thread_asks);
    RUN_TEST(test_a_job_that_ends_just_before_it_is_given_up);

    RUN_TEST(test_two_pins_each_way_round);
    RUN_TEST(test_the_first_call_after_a_pin_that_started_low);
    RUN_TEST(test_init_with_the_interrupts_off);
    RUN_TEST(test_init_puts_the_timer_right);

    RUN_TEST(test_crc8);
    RUN_TEST(test_version);
    RUN_TEST(test_null_pointers_are_caught_by_assert);

    return UNITY_END();
}
