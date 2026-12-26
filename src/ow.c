/**
 * @file        ow.c
 * @brief       1-Wire bus master on any GPIO pin, clocked by a timer interrupt, on the STM32 HAL.
 *
 * @author      Nima Askari (NimaLTD)
 * @website     https://nimaltd.com
 * @email       nima.askari@gmail.com
 * @github      https://www.github.com/nimaltd
 * @linkedin    https://www.linkedin.com/in/nimaltd
 * @youtube     https://www.youtube.com/@nimaltd
 * @instagram   https://instagram.com/github.nimaltd
 *
 * @copyright   (c) 2026 Nima Askari (NimaLTD)
 *              SPDX-License-Identifier: Apache-2.0
 *              See LICENSE.md in the project root for the full license text.
 */

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include "ow.h"
#include <string.h>

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

/* Standard speed, in microseconds, one tick of the timer each. The limits are
   the ones every 1-Wire device keeps, and an interrupt that comes late only
   makes a time longer, so each is near the end that leaves room for that. */

/* The reset holds the line low for at least 480, and a DS2431 wants no more
   than 640. */
#define OW_RESET_US         500U

/* A device answers 15 to 60 after the reset and holds the line for 60 to 240.
   One look can miss the shortest answer if the interrupt is late. Two looks
   this far apart cannot: an answer over by the second was there at the first. */
#define OW_PRESENCE_US      40U

/* The rest of the 480 the line needs after a reset, 10 to spare. */
#define OW_RESET_END_US     410U

/* A slot that sends a 1 and a slot that reads are the same on the line: low for
   1 to 15, then let go. A device that answers 0 keeps the line low until 15
   at least, so the line is read just before that, which gives it the most time
   to rise. */
#define OW_LOW_US           3U
#define OW_SAMPLE_US        13U
#define OW_SLOT_US          70U

/* A slot that sends a 0: low for 60 to 120, then time to rise. */
#define OW_WRITE_0_US       65U
#define OW_RECOVERY_US      10U

/* How long a job may take in milliseconds before ow_process() gives up on the
   timer: three times what the bus needs, 0.6 for a byte and 16 for one pass of
   a search. */
#define OW_BUDGET_MS        10U
#define OW_BUDGET_BYTE_MS   2U
#define OW_BUDGET_PASS_MS   50U

/* The ROM commands, the first byte after every reset. */
#define OW_MATCH_ROM        0x55U
#define OW_SKIP_ROM         0xCCU
#define OW_SEARCH_ROM       0xF0U

/* The bits of a ROM code, and of the family byte it starts with. */
#define OW_ROM_BITS         64U
#define OW_FAMILY_BITS      8U

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief What the next timer interrupt does.
 */
typedef enum
{
    OW_STEP_IDLE      = 0, /**< Nothing: no job.                                  */
    OW_STEP_DONE      = 1, /**< Nothing: the job ended, and nobody has asked yet. */
    OW_STEP_CLAIMED   = 2, /**< Nothing: a call has the bus and fills its job in. */
    OW_STEP_RELEASE   = 3, /**< Ends the reset pulse.                             */
    OW_STEP_PRESENCE  = 4, /**< Looks for an answer the first time.               */
    OW_STEP_PRESENCE2 = 5, /**< Looks for an answer the second time.              */
    OW_STEP_RESET_END = 6, /**< Judges the reset and starts the first slot.       */
    OW_STEP_SLOT      = 7, /**< Starts the next slot, or ends the job.            */
    OW_STEP_WRITE_0   = 8, /**< Ends the low of a 0.                              */
    OW_STEP_END       = 9, /**< Ends the job. How is in the handle already.       */

} ow_step_t;

/*
 * ****************************************************************************************************
 * Private function prototypes
 * ****************************************************************************************************
*/

static bool     ow_claim(ow_t *handle);
static ow_err_t ow_start(ow_t *handle, uint32_t budget);
static bool     ow_running(ow_t *handle, bool waited, ow_err_t *result);
static ow_err_t ow_finish(ow_t *handle);
static void     ow_end(ow_t *handle, ow_err_t result);
static void     ow_end_after_slot(ow_t *handle, ow_err_t result);
static void     ow_reset(ow_t *handle);
static void     ow_next_slot(ow_t *handle);
static void     ow_byte_slot(ow_t *handle);
static void     ow_search_slot(ow_t *handle);
static void     ow_search_choose(ow_t *handle, bool all_1, bool all_0);
static void     ow_search_pass_end(ow_t *handle);
static bool     ow_slot(ow_t *handle, bool one);
static void     ow_arm(const ow_t *handle, uint32_t us);
static void     ow_until(const ow_t *handle, uint32_t us);
static bool     ow_is_low(const ow_t *handle);

/*
 * ****************************************************************************************************
 * Public function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Set up a bus on one open drain pin.
 *
 * @param[out] handle  Handle to set up.
 * @param[in]  htim    A timer for this bus alone, at 1 MHz, with its interrupt on.
 * @param[in]  port    Port of the pin.
 * @param[in]  pin     The pin, an open drain output with a pull up on the line.
 * @return OW_ERR_NONE or OW_ERR_MUTEX.
 */
ow_err_t ow_init(ow_t *handle, TIM_HandleTypeDef *htim, GPIO_TypeDef *port, uint16_t pin)
{
    /* One pin that does both. */
    const ow_pin_t both = { port, pin, false };

    return ow_init_dual(handle, htim, &both, &both);
}

/*****************************************************************************************************/
/**
 * @brief Set up a bus with one pin that drives the line and another that reads it.
 *
 * @param[out] handle  Handle to set up.
 * @param[in]  htim    A timer for this bus alone, at 1 MHz, with its interrupt on.
 * @param[in]  tx      The pin that drives the line, an output.
 * @param[in]  rx      The pin that reads the line, an input.
 * @return OW_ERR_NONE or OW_ERR_MUTEX.
 */
ow_err_t ow_init_dual(ow_t *handle, TIM_HandleTypeDef *htim, const ow_pin_t *tx, const ow_pin_t *rx)
{
    ow_err_t err = OW_ERR_MUTEX;

    assert_param(handle != NULL);
    assert_param(htim != NULL);
    assert_param(htim->Instance != NULL);
    assert_param((tx != NULL) && (tx->port != NULL));
    assert_param((rx != NULL) && (rx->port != NULL));

    /* No timer marks the handle as not set up, and every call refuses it. */
    handle->priv.htim   = NULL;
    handle->priv.step   = (uint8_t)OW_STEP_IDLE;
    handle->priv.waited = false;
    handle->priv.result = OW_ERR_NONE;

    /* The low half of BSRR sets a pin and the high half clears it. Worked out
       once, here, so a slot only has to write or compare a word. */
    handle->priv.tx_port = tx->port;
    handle->priv.tx_low  = tx->inverted ? (uint32_t)tx->pin : ((uint32_t)tx->pin << 16U);
    handle->priv.tx_high = tx->inverted ? ((uint32_t)tx->pin << 16U) : (uint32_t)tx->pin;
    handle->priv.rx_port = rx->port;
    handle->priv.rx_mask = (uint32_t)rx->pin;
    handle->priv.rx_low  = rx->inverted ? (uint32_t)rx->pin : 0U;

    if (osal_mutex_create(&handle->priv.mutex) == OSAL_ERR_NONE)
    {
        handle->priv.htim = htim;
        err               = OW_ERR_NONE;

        /* One pulse mode: the timer counts one time and stops, so an interrupt
           that comes late finds it waiting and never a second time run out.
           Only that overflow may raise the interrupt. Everything else in CR1
           is 0, so the timer counts up, and a new ARR counts at once, however
           CubeMX set it up. */
        htim->Instance->CR1 = TIM_CR1_OPM | TIM_CR1_URS;

        /* Let the line go. A pin that CubeMX started low was one long reset, and
           the devices answer it now, for up to 300 us. The first job would run
           into that, so it waits here until they are through. */
        handle->priv.tx_port->BSRR = handle->priv.tx_high;
        ow_arm(handle, OW_RESET_US);
        ow_until(handle, OW_RESET_US);

        __HAL_TIM_CLEAR_FLAG(htim, TIM_FLAG_UPDATE);
        __HAL_TIM_ENABLE_IT(htim, TIM_IT_UPDATE);
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Move the bus on. Call it from the timer's interrupt, HAL_TIM_PeriodElapsedCallback().
 *
 * @param[in,out] handle  Handle from ow_init().
 */
void ow_irq(ow_t *handle)
{
    assert_param(handle != NULL);

    switch ((ow_step_t)handle->priv.step)
    {
        case OW_STEP_RELEASE:
            handle->priv.tx_port->BSRR = handle->priv.tx_high;
            handle->priv.step          = (uint8_t)OW_STEP_PRESENCE;
            ow_arm(handle, OW_PRESENCE_US);
            break;

        case OW_STEP_PRESENCE:
            handle->priv.present = ow_is_low(handle);
            handle->priv.step    = (uint8_t)OW_STEP_PRESENCE2;
            ow_arm(handle, OW_PRESENCE_US);
            break;

        case OW_STEP_PRESENCE2:
            handle->priv.present = handle->priv.present || ow_is_low(handle);
            handle->priv.step    = (uint8_t)OW_STEP_RESET_END;
            ow_arm(handle, OW_RESET_END_US);
            break;

        case OW_STEP_RESET_END:
            /* A shorted line looks like an answer here. The first 1 of the ROM
               command finds that out. */
            if (handle->priv.present)
            {
                ow_next_slot(handle);
            }
            else
            {
                ow_end(handle, OW_ERR_NO_DEVICE);
            }
            break;

        case OW_STEP_WRITE_0:
            handle->priv.tx_port->BSRR = handle->priv.tx_high;
            handle->priv.step          = (uint8_t)OW_STEP_SLOT;
            ow_arm(handle, OW_RECOVERY_US);
            break;

        case OW_STEP_SLOT:
            ow_next_slot(handle);
            break;

        case OW_STEP_END:
            ow_end(handle, handle->priv.result);
            break;

        case OW_STEP_IDLE:
        case OW_STEP_DONE:
        case OW_STEP_CLAIMED:
        default:
            /* No job runs, so the interrupt is not ours. */
            break;
    }
}

/*****************************************************************************************************/
/**
 * @brief Send a command, then tx_len bytes, then read rx_len bytes. Not from an interrupt.
 *
 * @param[in,out] handle   Handle from ow_init().
 * @param[in]     rom      The device, or NULL for every device on the bus.
 * @param[in]     command  The device's function command, 0xBE for one.
 * @param[in]     tx       Bytes to send after it, or NULL for none.
 * @param[in]     tx_len   How many.
 * @param[out]    rx       Where the bytes read go, or NULL for none.
 * @param[in]     rx_len   How many to read.
 * @return OW_ERR_NONE once every byte has moved, or the OW_ERR_ value that says what went wrong.
 */
ow_err_t ow_xfer(ow_t *handle, const ow_rom_t *rom, uint8_t command, const uint8_t *tx, size_t tx_len,
                 uint8_t *rx, size_t rx_len)
{
    ow_err_t err = OW_ERR_INVALID;

    assert_param(handle != NULL);

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if (handle->priv.htim == NULL)
        {
            break;
        }

        /* For ever is safe: whoever has the bus gives it back within the time
           its own job may take. */
        if (osal_mutex_lock(&handle->priv.mutex, HAL_MAX_DELAY) != OSAL_ERR_NONE)
        {
            err = OW_ERR_MUTEX;
            break;
        }

        /* Held until the result is read, and the result is kept for this call:
           another thread may ask ow_process() meanwhile. A call refused as busy
           started nothing, so there is nothing to wait for. */
        handle->priv.waited = true;
        err                 = ow_xfer_nb(handle, rom, command, tx, tx_len, rx, rx_len);

        if (err == OW_ERR_NONE)
        {
            err = ow_finish(handle);
        }

        handle->priv.waited = false;
        osal_mutex_unlock(&handle->priv.mutex);
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Find the devices on the bus. Not from an interrupt.
 *
 * @param[in,out] handle  Handle from ow_init().
 * @param[in]     family  The only family code to look for, or 0 for every device.
 * @param[out]    roms    Where the ROM codes go.
 * @param[in]     max     How many fit.
 * @param[out]    found   How many it holds, also after an error.
 * @return OW_ERR_NONE once every device is found, or the OW_ERR_ value that says what went wrong.
 */
ow_err_t ow_search(ow_t *handle, uint8_t family, ow_rom_t *roms, size_t max, size_t *found)
{
    ow_err_t err = OW_ERR_INVALID;

    assert_param(handle != NULL);

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if (handle->priv.htim == NULL)
        {
            break;
        }

        /* For ever is safe: whoever has the bus gives it back within the time
           its own job may take. */
        if (osal_mutex_lock(&handle->priv.mutex, HAL_MAX_DELAY) != OSAL_ERR_NONE)
        {
            err = OW_ERR_MUTEX;
            break;
        }

        /* Held until the result is read, and the result is kept for this call:
           another thread may ask ow_process() meanwhile. A call refused as busy
           started nothing, so there is nothing to wait for. */
        handle->priv.waited = true;
        err                 = ow_search_nb(handle, family, roms, max, found);

        if (err == OW_ERR_NONE)
        {
            err = ow_finish(handle);
        }

        handle->priv.waited = false;
        osal_mutex_unlock(&handle->priv.mutex);
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief ow_xfer() as a job. Returns at once, and the timer does the rest.
 *
 * Until ow_process() has returned something other than OW_ERR_BUSY, tx and rx
 * must stay where they are.
 *
 * @param[in,out] handle   Handle from ow_init().
 * @param[in]     rom      The device, or NULL for every device on the bus.
 * @param[in]     command  The device's function command, 0xBE for one.
 * @param[in]     tx       Bytes to send after it, or NULL for none.
 * @param[in]     tx_len   How many.
 * @param[out]    rx       Where the bytes read go, or NULL for none.
 * @param[in]     rx_len   How many to read.
 * @return OW_ERR_NONE once started, or the OW_ERR_ value that says what went wrong.
 */
ow_err_t ow_xfer_nb(ow_t *handle, const ow_rom_t *rom, uint8_t command, const uint8_t *tx, size_t tx_len,
                    uint8_t *rx, size_t rx_len)
{
    ow_err_t err = OW_ERR_INVALID;

    assert_param(handle != NULL);
    assert_param((tx != NULL) || (tx_len == 0U));
    assert_param((rx != NULL) || (rx_len == 0U));

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if (handle->priv.htim == NULL)
        {
            /* ow_process() reports it too. */
            handle->priv.result = err;
            break;
        }

        if (!ow_claim(handle))
        {
            err = OW_ERR_BUSY;
            break;
        }

        /* No break from here on: the bus is taken, and ow_start() either starts
           the job or gives the bus back. */
        if (rom != NULL)
        {
            handle->priv.head[0] = OW_MATCH_ROM;
            (void)memcpy(&handle->priv.head[1], rom, sizeof(*rom));
            handle->priv.head_len = 1U + (uint8_t)sizeof(*rom);
        }
        else
        {
            handle->priv.head[0]  = OW_SKIP_ROM;
            handle->priv.head_len = 1U;
        }

        handle->priv.head[handle->priv.head_len] = command;
        handle->priv.head_len++;

        handle->priv.tx      = tx;
        handle->priv.tx_left = tx_len;
        handle->priv.rx      = rx;
        handle->priv.rx_left = rx_len;
        handle->priv.roms    = NULL;

        err = ow_start(handle, OW_BUDGET_MS +
                               (OW_BUDGET_BYTE_MS *
                                (uint32_t)(sizeof(handle->priv.head) + tx_len + rx_len)));
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief ow_search() as a job. Returns at once, and the timer does the rest.
 *
 * Until ow_process() has returned something other than OW_ERR_BUSY, roms and
 * found must stay where they are.
 *
 * @param[in,out] handle  Handle from ow_init().
 * @param[in]     family  The only family code to look for, or 0 for every device.
 * @param[out]    roms    Where the ROM codes go.
 * @param[in]     max     How many fit.
 * @param[out]    found   How many it holds, also after an error.
 * @return OW_ERR_NONE once started, or the OW_ERR_ value that says what went wrong.
 */
ow_err_t ow_search_nb(ow_t *handle, uint8_t family, ow_rom_t *roms, size_t max, size_t *found)
{
    ow_err_t err = OW_ERR_INVALID;

    assert_param(handle != NULL);
    assert_param(roms != NULL);
    assert_param(max > 0U);
    assert_param(found != NULL);

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if (handle->priv.htim == NULL)
        {
            /* ow_process() reports it too. */
            handle->priv.result = err;
            break;
        }

        if (!ow_claim(handle))
        {
            err = OW_ERR_BUSY;
            break;
        }

        /* No break from here on: the bus is taken, and ow_start() either starts
           the job or gives the bus back. */
        *found                 = 0U;
        handle->priv.head[0]   = OW_SEARCH_ROM;
        handle->priv.head_len  = 1U;
        handle->priv.roms      = roms;
        handle->priv.found     = found;
        handle->priv.max       = max;
        handle->priv.family    = family;
        handle->priv.fork      = 0U;
        handle->priv.next_fork = 0U;

        err = ow_start(handle, OW_BUDGET_MS + (OW_BUDGET_PASS_MS * (uint32_t)max));
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Say how the job goes. Returns at once. Not from an interrupt.
 *
 * @param[in,out] handle  Handle from ow_init().
 * @return OW_ERR_BUSY while the job runs, then how it ended: OW_ERR_NONE when it worked. Asked
 *         again, it says the same until the next job.
 */
ow_err_t ow_process(ow_t *handle)
{
    ow_err_t result = OW_ERR_BUSY;

    assert_param(handle != NULL);

    /* Left at BUSY while the job runs. Once it has ended the bus is free for
       the next one. */
    (void)ow_running(handle, false, &result);

    return result;
}

/*****************************************************************************************************/
/**
 * @brief CRC-8 of 1-Wire, x^8 + x^5 + x^4 + 1.
 *
 * @param[in] data  The bytes.
 * @param[in] len   How many.
 * @return The CRC. 0 over data followed by its own CRC byte.
 */
uint8_t ow_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0U;

    assert_param((data != NULL) || (len == 0U));

    for (size_t i = 0U; i < len; i++)
    {
        crc ^= data[i];

        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            /* Lowest bit first, as the bus sends it, so the polynomial is
               mirrored. */
            crc = ((crc & 1U) != 0U) ? (uint8_t)((crc >> 1U) ^ 0x8CU) : (uint8_t)(crc >> 1U);
        }
    }

    return crc;
}

/*
 * ****************************************************************************************************
 * Private function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Take the bus for a new job, unless one has it.
 *
 * @param[in,out] handle  Handle from ow_init().
 * @return true when the bus is this caller's.
 */
static bool ow_claim(ow_t *handle)
{
    bool     claimed = false;
    uint32_t primask = __get_PRIMASK();

    /* Two threads may ask at once, and only one may get it. */
    __disable_irq();

    if (handle->priv.step == (uint8_t)OW_STEP_IDLE)
    {
        handle->priv.step = (uint8_t)OW_STEP_CLAIMED;
        claimed           = true;
    }

    __set_PRIMASK(primask);

    return claimed;
}

/*****************************************************************************************************/
/**
 * @brief Start the job the handle describes, or give the bus back when the line is low.
 *
 * @param[in,out] handle  Handle with its bus taken and its job filled in.
 * @param[in]     budget  Milliseconds the job may take.
 * @return OW_ERR_NONE, or OW_ERR_BUS.
 */
static ow_err_t ow_start(ow_t *handle, uint32_t budget)
{
    ow_err_t err = OW_ERR_NONE;

    if (ow_is_low(handle))
    {
        /* Shorted, or no pull up. ow_process() reports it too. */
        err                 = OW_ERR_BUS;
        handle->priv.result = err;
        handle->priv.step   = (uint8_t)OW_STEP_IDLE;
    }
    else
    {
        /* With the interrupts off, so a thread that loses the CPU here neither
           spends the job's time nor holds the line low until it is back. */
        uint32_t primask = __get_PRIMASK();

        __disable_irq();

        handle->priv.budget = budget;
        handle->priv.start  = HAL_GetTick();
        ow_reset(handle);

        __set_PRIMASK(primask);
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Whether the job still runs, and how it ended once it has not.
 *
 * @param[in,out] handle  Handle from ow_init().
 * @param[in]     waited  true from ow_xfer() and ow_search(), which wait for their own job.
 * @param[out]    result  How the last job ended. Left alone while one runs.
 * @return true while a job runs.
 */
static bool ow_running(ow_t *handle, bool waited, ow_err_t *result)
{
    bool     running = true;
    uint32_t primask = __get_PRIMASK();

    /* All at one moment: the job may end in the timer's interrupt, and another
       thread may start one. */
    __disable_irq();

    if ((handle->priv.step > (uint8_t)OW_STEP_CLAIMED) &&
        ((HAL_GetTick() - handle->priv.start) > handle->priv.budget))
    {
        /* The timer's interrupt never came, or stopped coming. */
        ow_end(handle, OW_ERR_TIMEOUT);
    }

    if (handle->priv.step == (uint8_t)OW_STEP_IDLE)
    {
        /* Asked again, or refused before it started. */
        running = false;
    }
    else if ((handle->priv.step == (uint8_t)OW_STEP_DONE) && (handle->priv.waited == waited))
    {
        handle->priv.step = (uint8_t)OW_STEP_IDLE;
        running           = false;
    }
    else
    {
        /* Not over, or over but for a waiting call in another thread, which has
           yet to read how it ended. */
    }

    if (!running)
    {
        *result = handle->priv.result;
    }

    __set_PRIMASK(primask);

    return running;
}

/*****************************************************************************************************/
/**
 * @brief Wait until the job ow_xfer() or ow_search() started has ended.
 *
 * @param[in,out] handle  Handle from ow_init().
 * @return How it ended.
 */
static ow_err_t ow_finish(ow_t *handle)
{
    ow_err_t result = OW_ERR_NONE;

    /* The timer does the work. With an RTOS the other threads run meanwhile. */
    while (ow_running(handle, true, &result))
    {
        osal_pause();
    }

    return result;
}

/*****************************************************************************************************/
/**
 * @brief End the job. The bus stays taken until ow_running() has passed the result on.
 *
 * @param[in,out] handle  Handle with a job.
 * @param[in]     result  How it ended.
 */
static void ow_end(ow_t *handle, ow_err_t result)
{
    /* After a timeout the line may still be low, and an interrupt that never ran
       still wait to. The next job wants neither. */
    handle->priv.tx_port->BSRR = handle->priv.tx_high;
    __HAL_TIM_CLEAR_FLAG(handle->priv.htim, TIM_FLAG_UPDATE);

    handle->priv.result = result;
    handle->priv.step   = (uint8_t)OW_STEP_DONE;
}

/*****************************************************************************************************/
/**
 * @brief End the job once the slot that runs is over.
 *
 * A device that sends a 0 holds the line for up to 60 us, and the line was read
 * at 13. Ended there, the next job could start on a line still low.
 *
 * @param[in,out] handle  Handle in a slot, with its timer armed.
 * @param[in]     result  How the job ends.
 */
static void ow_end_after_slot(ow_t *handle, ow_err_t result)
{
    handle->priv.result = result;
    handle->priv.step   = (uint8_t)OW_STEP_END;
}

/*****************************************************************************************************/
/**
 * @brief Pull the line low for a reset. The timer does the rest.
 *
 * @param[in,out] handle  Handle with a job.
 */
static void ow_reset(ow_t *handle)
{
    handle->priv.head_at = 0U;
    handle->priv.bit     = 0U;
    handle->priv.phase   = 0U;

    /* Low first: an interrupt in between only makes the pulse longer. */
    handle->priv.step          = (uint8_t)OW_STEP_RELEASE;
    handle->priv.tx_port->BSRR = handle->priv.tx_low;
    ow_arm(handle, OW_RESET_US);
}

/*****************************************************************************************************/
/**
 * @brief Run the slot that comes next, or end the job when there is none.
 *
 * @param[in,out] handle  Handle with a job, past its reset.
 */
static void ow_next_slot(ow_t *handle)
{
    if (handle->priv.head_at < handle->priv.head_len)
    {
        ow_byte_slot(handle);
    }
    else if (handle->priv.roms != NULL)
    {
        ow_search_slot(handle);
    }
    else if ((handle->priv.tx_left > 0U) || (handle->priv.rx_left > 0U))
    {
        ow_byte_slot(handle);
    }
    else
    {
        /* Every byte has moved. A line that was shorted on the way read as
           zeros, and zeros pass the CRC, so it is looked at once more. */
        ow_end(handle, ow_is_low(handle) ? OW_ERR_BUS : OW_ERR_NONE);
    }
}

/*****************************************************************************************************/
/**
 * @brief Run one slot of a byte, lowest bit first, and put the byte away after its last.
 *
 * @param[in,out] handle  Handle with a byte to send or to read.
 */
static void ow_byte_slot(ow_t *handle)
{
    bool head    = (handle->priv.head_at < handle->priv.head_len);
    bool reading = (!head && (handle->priv.tx_left == 0U));
    bool one     = false;
    bool high    = false;

    if (handle->priv.bit == 0U)
    {
        /* To read is to send ones and see which of them a device pulls low. */
        if (head)
        {
            handle->priv.shift = handle->priv.head[handle->priv.head_at];
        }
        else
        {
            handle->priv.shift = reading ? 0xFFU : *handle->priv.tx;
        }
    }

    one  = ((handle->priv.shift & 1U) != 0U);
    high = ow_slot(handle, one);

    /* The bit sent leaves at the bottom, and what the line said comes in at the
       top: after eight, a byte read is in place. */
    handle->priv.shift = (uint8_t)((handle->priv.shift >> 1U) | (high ? 0x80U : 0U));
    handle->priv.bit++;

    if (one && !high && !reading)
    {
        /* No device answers while it is sent to, so something else holds the
           line, or it rises too slowly to be read. */
        ow_end_after_slot(handle, OW_ERR_BUS);
    }
    else if (handle->priv.bit == 8U)
    {
        handle->priv.bit = 0U;

        if (head)
        {
            handle->priv.head_at++;
        }
        else if (reading)
        {
            *handle->priv.rx = handle->priv.shift;
            handle->priv.rx++;
            handle->priv.rx_left--;
        }
        else
        {
            handle->priv.tx++;
            handle->priv.tx_left--;
        }
    }
    else
    {
        /* More bits of this byte to go. */
    }
}

/*****************************************************************************************************/
/**
 * @brief Run one slot of a search, or end the pass after the last bit.
 *
 * Every device still in sends a bit of its ROM code, then the opposite of it.
 * Then the master says which of the two goes on, and the devices with the other
 * one drop out. After 64 bits one device is left, and the handle has its code.
 *
 * @param[in,out] handle  Handle with a search, past its command.
 */
static void ow_search_slot(ow_t *handle)
{
    if (handle->priv.bit == OW_ROM_BITS)
    {
        ow_search_pass_end(handle);
    }
    else if (handle->priv.phase == 0U)
    {
        /* A 1 comes through only when no device sends a 0. */
        handle->priv.shift = ow_slot(handle, true) ? 1U : 0U;
        handle->priv.phase = 1U;
    }
    else if (handle->priv.phase == 1U)
    {
        ow_search_choose(handle, (handle->priv.shift != 0U), ow_slot(handle, true));
        handle->priv.phase = 2U;
    }
    else
    {
        (void)ow_slot(handle, (handle->priv.shift != 0U));
        handle->priv.phase = 0U;
        handle->priv.bit++;
    }
}

/*****************************************************************************************************/
/**
 * @brief Choose which devices stay in the search, from what they sent.
 *
 * @param[in,out] handle  Handle with a search. Its shift takes the choice.
 * @param[in]     all_1   Every device still in has a 1 here.
 * @param[in]     all_0   Every device still in has a 0 here.
 */
static void ow_search_choose(ow_t *handle, bool all_1, bool all_0)
{
    uint8_t *code = &handle->priv.head[1U + (handle->priv.bit / 8U)];
    uint8_t mask  = (uint8_t)(1U << (handle->priv.bit % 8U));
    uint8_t place = handle->priv.bit + 1U;
    bool    one   = all_1;

    if (all_1 && all_0)
    {
        /* Nobody sent anything: the last device has left, or all of those this
           pass came back for. */
        ow_end_after_slot(handle, OW_ERR_NO_DEVICE);
    }
    else if ((handle->priv.family != 0U) && (handle->priv.bit < OW_FAMILY_BITS))
    {
        /* The family is the first byte of the code, so the devices of every
           other one are sent away before the pass has really begun. */
        one = ((handle->priv.family & mask) != 0U);

        if (one ? all_0 : all_1)
        {
            /* None of this family, which is an answer and not an error, unless
               this pass came back for one. */
            ow_end_after_slot(handle, (handle->priv.fork == 0U) ? OW_ERR_NONE : OW_ERR_NO_DEVICE);
        }
    }
    else
    {
        /* Where some devices have a 1 and some a 0 is a fork. Up to the one this
           pass is for, go the way the last pass went, whose code is still in
           head. There take the 1, since the last pass took the 0. Do so even if
           nobody is that way any more: the other way leads to devices found
           already. Beyond it is new ground, where the 0 comes first. */
        if (place <= handle->priv.fork)
        {
            one = (place == handle->priv.fork) || ((*code & mask) != 0U);
        }

        /* Every 0 taken at a fork leaves a 1 to come back for, the last one
           first. */
        if (!one && !all_0)
        {
            handle->priv.next_fork = place;
        }
    }

    *code              = one ? (uint8_t)(*code | mask) : (uint8_t)(*code & (uint8_t)~mask);
    handle->priv.shift = one ? 1U : 0U;
}

/*****************************************************************************************************/
/**
 * @brief Keep the device a pass has found, then start the next pass or end the search.
 *
 * @param[in,out] handle  Handle with a search at the end of a pass.
 */
static void ow_search_pass_end(ow_t *handle)
{
    if (ow_is_low(handle))
    {
        /* Shorted on the way. It read as zeros, and zeros pass the CRC. */
        ow_end(handle, OW_ERR_BUS);
    }
    else if (ow_crc8(&handle->priv.head[1], sizeof(ow_rom_t)) != 0U)
    {
        /* A bit was read wrong, so the forks are wrong too, and going on could
           miss devices without a word. */
        ow_end(handle, OW_ERR_CRC);
    }
    else
    {
        (void)memcpy(&handle->priv.roms[*handle->priv.found], &handle->priv.head[1], sizeof(ow_rom_t));
        (*handle->priv.found)++;

        handle->priv.fork      = handle->priv.next_fork;
        handle->priv.next_fork = 0U;

        if (handle->priv.fork == 0U)
        {
            /* No fork left to come back for: that was the last device. */
            ow_end(handle, OW_ERR_NONE);
        }
        else if (*handle->priv.found == handle->priv.max)
        {
            ow_end(handle, OW_ERR_FULL);
        }
        else
        {
            ow_reset(handle);
        }
    }
}

/*****************************************************************************************************/
/**
 * @brief Run one slot. A slot that reads is the same as one that sends a 1.
 *
 * @param[in,out] handle  Handle with a job.
 * @param[in]     one     Send a 1, or read. Otherwise send a 0.
 * @return What the line said, true for a 1. A 0 sent is always false.
 */
static bool ow_slot(ow_t *handle, bool one)
{
    bool high = false;

    if (one)
    {
        /* From the falling edge to the look at the line there are 15 us, too
           few for an interrupt of their own, and every other one is kept out:
           a few us in the wrong place would turn this bit over. */
        uint32_t primask = __get_PRIMASK();

        handle->priv.step = (uint8_t)OW_STEP_SLOT;
        __disable_irq();

        ow_arm(handle, OW_SLOT_US);
        handle->priv.tx_port->BSRR = handle->priv.tx_low;
        ow_until(handle, OW_LOW_US);
        handle->priv.tx_port->BSRR = handle->priv.tx_high;
        ow_until(handle, OW_SAMPLE_US);
        high = !ow_is_low(handle);

        __set_PRIMASK(primask);
    }
    else
    {
        /* Low first: an interrupt in between only makes the pulse longer, and
           it has 55 us to spare. */
        handle->priv.step          = (uint8_t)OW_STEP_WRITE_0;
        handle->priv.tx_port->BSRR = handle->priv.tx_low;
        ow_arm(handle, OW_WRITE_0_US);
    }

    return high;
}

/*****************************************************************************************************/
/**
 * @brief Have the timer's interrupt come once, us microseconds from now.
 *
 * @param[in] handle  Handle with a job.
 * @param[in] us      Microseconds.
 */
static void ow_arm(const ow_t *handle, uint32_t us)
{
    /* Counted from now and not from the last interrupt, so one that came late
       takes nothing from this time. */
    __HAL_TIM_SET_COUNTER(handle->priv.htim, 0U);
    __HAL_TIM_SET_AUTORELOAD(handle->priv.htim, us - 1U);
    __HAL_TIM_ENABLE(handle->priv.htim);
}

/*****************************************************************************************************/
/**
 * @brief Wait until us microseconds have gone since ow_arm().
 *
 * @param[in] handle  Handle with its timer armed for longer than that.
 * @param[in] us      Microseconds.
 */
static void ow_until(const ow_t *handle, uint32_t us)
{
    /* A timer set up too fast may run out between two looks. It stops at 0 then,
       and waiting for it with the interrupts off would never end. */
    while ((__HAL_TIM_GET_COUNTER(handle->priv.htim) < us) &&
           ((handle->priv.htim->Instance->CR1 & TIM_CR1_CEN) != 0U))
    {
        /* A few microseconds. */
    }
}

/*****************************************************************************************************/
/**
 * @brief Whether the line is low.
 *
 * @param[in] handle  Handle from ow_init().
 * @return true when low.
 */
static bool ow_is_low(const ow_t *handle)
{
    return ((handle->priv.rx_port->IDR & handle->priv.rx_mask) == handle->priv.rx_low);
}
