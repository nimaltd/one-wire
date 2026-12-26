/**
 * @file        ow.h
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

#ifndef OW_H
#define OW_H

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "main.h"
#include "osal.h"
#include "ow_version.h"

#ifdef __cplusplus
extern "C"
{
#endif

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Error values returned by every function.
 */
typedef enum
{
    OW_ERR_NONE      = 0, /**< Done, or from a _nb call, started.                     */
    OW_ERR_INVALID   = 1, /**< A handle with no ow_init().                            */
    OW_ERR_BUS       = 2, /**< The line is low when it should be high.                */
    OW_ERR_NO_DEVICE = 3, /**< No device answered the reset, or one left in a search. */
    OW_ERR_CRC       = 4, /**< A search read a damaged ROM code. Search again.        */
    OW_ERR_FULL      = 5, /**< More devices than the array holds. It holds the first. */
    OW_ERR_TIMEOUT   = 6, /**< The timer's interrupt does not come.                   */
    OW_ERR_MUTEX     = 7, /**< The RTOS could not create or take the mutex.           */
    OW_ERR_BUSY      = 8, /**< A job still runs: ask ow_process() again.              */

} ow_err_t;

/*****************************************************************************************************/
/**
 * @brief The ROM code every device is born with, in the order it goes over the bus.
 */
typedef struct
{
    uint8_t family;    /**< What the device is: 0x28 for a DS18B20. */
    uint8_t serial[6]; /**< Its own number, lowest byte first.      */
    uint8_t crc;       /**< ow_crc8() of the seven bytes above.     */

} ow_rom_t;

/*****************************************************************************************************/
/**
 * @brief One pin of a bus that uses two, for ow_init_dual().
 */
typedef struct
{
    GPIO_TypeDef *port;    /**< Port of the pin.                                */
    uint16_t     pin;      /**< The pin.                                        */
    bool         inverted; /**< true when the pin is high while the bus is low. */

} ow_pin_t;

/*****************************************************************************************************/
/**
 * @brief What the library keeps for itself. Not yours to read or to change.
 */
typedef struct
{
    TIM_HandleTypeDef *htim;     /**< The timer that clocks the bus, NULL until ow_init() works. */
    GPIO_TypeDef      *tx_port;  /**< Port that drives the line.                                 */
    GPIO_TypeDef      *rx_port;  /**< Port that reads it, the same one with a single pin.        */
    uint32_t          tx_low;    /**< What BSRR takes to pull the line low.                      */
    uint32_t          tx_high;   /**< What BSRR takes to let it go.                              */
    uint32_t          rx_mask;   /**< The pin's bit in IDR.                                      */
    uint32_t          rx_low;    /**< What that bit reads while the line is low.                 */
    osal_mutex_t      mutex;     /**< Lets one thread use the bus at a time.                     */
    uint32_t          start;     /**< HAL_GetTick() when the job started.                        */
    uint32_t          budget;    /**< Milliseconds it may take.                                  */
    __IO uint8_t      step;      /**< What the next timer interrupt does.                        */
    bool              waited;    /**< The job is one that ow_xfer() or ow_search() waits for.    */
    bool              present;   /**< Whether a device answered the reset.                       */
    ow_err_t          result;    /**< How the last job ended.                                    */
    uint8_t           head[10];  /**< ROM command, ROM code and function command.                */
    uint8_t           head_len;  /**< Bytes of it to send.                                       */
    uint8_t           head_at;   /**< Bytes of it sent.                                          */
    uint8_t           bit;       /**< Bits done of the byte, or of the ROM code in a search.     */
    uint8_t           shift;     /**< The byte on its way, lowest bit next.                      */
    const uint8_t     *tx;       /**< The caller's bytes to send after head.                     */
    uint8_t           *rx;       /**< Where the bytes read go.                                   */
    size_t            tx_left;   /**< Bytes of tx to go.                                         */
    size_t            rx_left;   /**< Bytes of rx to go.                                         */
    ow_rom_t          *roms;     /**< Where a search puts what it finds, NULL in a transfer.     */
    size_t            *found;    /**< How many it has found.                                     */
    size_t            max;       /**< How many fit.                                              */
    uint8_t           family;    /**< The only family to look for, 0 for any.                    */
    uint8_t           phase;     /**< Which of a search's three slots per bit comes next.        */
    uint8_t           fork;      /**< Bit, from 1, where this pass takes the other branch.       */
    uint8_t           next_fork; /**< Last bit of this pass with a branch not taken yet.         */

} ow_priv_t;

/*****************************************************************************************************/
/**
 * @brief One 1-Wire bus. Declare one per bus and hand it to ow_init().
 */
typedef struct
{
    ow_priv_t priv; /**< The library's own. */

} ow_t;

/*
 * ****************************************************************************************************
 * Public function prototypes
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Set up a bus on one open drain pin.
 * @note  Call it once per handle. With an RTOS, only from a thread once the RTOS runs.
 */
ow_err_t ow_init(ow_t *handle, TIM_HandleTypeDef *htim, GPIO_TypeDef *port, uint16_t pin);

/*****************************************************************************************************/
/**
 * @brief Set up a bus with one pin that drives the line and another that reads it.
 */
ow_err_t ow_init_dual(ow_t *handle, TIM_HandleTypeDef *htim, const ow_pin_t *tx, const ow_pin_t *rx);

/*****************************************************************************************************/
/**
 * @brief Move the bus on. Call it from the timer's interrupt, HAL_TIM_PeriodElapsedCallback().
 */
void ow_irq(ow_t *handle);

/*****************************************************************************************************/
/**
 * @brief Send a command to one device, or to all with a NULL rom, then tx_len bytes, then read rx_len.
 */
ow_err_t ow_xfer(ow_t *handle, const ow_rom_t *rom, uint8_t command, const uint8_t *tx, size_t tx_len,
                 uint8_t *rx, size_t rx_len);

/*****************************************************************************************************/
/**
 * @brief Find the devices on the bus, all of them or one family.
 */
ow_err_t ow_search(ow_t *handle, uint8_t family, ow_rom_t *roms, size_t max, size_t *found);

/*****************************************************************************************************/
/**
 * @brief ow_xfer() as a job. Returns at once, and the timer does the rest.
 */
ow_err_t ow_xfer_nb(ow_t *handle, const ow_rom_t *rom, uint8_t command, const uint8_t *tx, size_t tx_len,
                    uint8_t *rx, size_t rx_len);

/*****************************************************************************************************/
/**
 * @brief ow_search() as a job. Returns at once, and the timer does the rest.
 */
ow_err_t ow_search_nb(ow_t *handle, uint8_t family, ow_rom_t *roms, size_t max, size_t *found);

/*****************************************************************************************************/
/**
 * @brief Say how the job goes: OW_ERR_BUSY while it runs, then how it ended. Returns at once.
 */
ow_err_t ow_process(ow_t *handle);

/*****************************************************************************************************/
/**
 * @brief CRC-8 of 1-Wire. Over data and the CRC byte that follows it, it gives 0.
 */
uint8_t ow_crc8(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* OW_H */
