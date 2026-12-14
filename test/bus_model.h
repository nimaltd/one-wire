/**
 * @file        bus_model.h
 * @brief       A model of a 1-Wire bus: the timer, the pins, the line and the devices on it.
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
 * @note        The devices keep to the times of the datasheets and not to what
 *              ow happens to do, and a referee watches every pulse the master
 *              makes. Each device can sit at either end of what the datasheets
 *              allow.
 */

#ifndef BUS_MODEL_H
#define BUS_MODEL_H

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "main.h"

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

#define BUS_MAX_DEVICES     24U
#define BUS_MEMORY          600U

/* The function commands the devices know, with the DS18B20's numbers. */
#define BUS_READ_MEMORY     0xBEU
#define BUS_WRITE_MEMORY    0x4EU

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief One device. The times are in microseconds, with what the datasheets allow.
 */
typedef struct
{
    /* What it is. */
    uint8_t  rom[8];
    uint8_t  memory[BUS_MEMORY]; /**< BUS_READ_MEMORY sends it, BUS_WRITE_MEMORY fills it. */
    size_t   written;            /**< Bytes BUS_WRITE_MEMORY has put there.                */
    bool     gone;               /**< Taken off the bus.                                   */

    /* Its own times. */
    uint32_t presence_after;     /**< 15 to 60 after the reset.                            */
    uint32_t presence_for;       /**< 60 to 240.                                           */
    uint32_t sample_at;          /**< 15 to 60 after the falling edge.                     */
    uint32_t hold_0;             /**< 15 to 60 after the falling edge.                     */

    /* What it is doing. */
    int      state;
    bool     pulling;            /**< Holds the line low.                                  */
    uint64_t fell;               /**< When the line last fell, in ns.                      */
    uint64_t rose;               /**< When the reset ended, in ns.                         */
    bool     sample_due;         /**< Has yet to look at the line in this slot.            */
    bool     sending;            /**< This slot is for it to send.                         */
    bool     bit_out;            /**< What it sends.                                       */
    uint32_t bit;                /**< Bits done of the byte or the ROM code.               */
    uint32_t phase;              /**< Of a search.                                         */
    uint32_t at;                 /**< Byte of the memory.                                  */
    uint8_t  byte_in;            /**< Bits received so far.                                */
    bool     match;              /**< The ROM code so far is its own.                      */

} bus_device_t;

/*****************************************************************************************************/
/**
 * @brief How the world behaves. bus_reset() puts the ordinary values in.
 */
typedef struct
{
    bus_device_t device[BUS_MAX_DEVICES];
    size_t       devices;

    /* The wiring. */
    GPIO_TypeDef *tx_port;
    GPIO_TypeDef *rx_port;
    uint32_t     tx_pin;
    uint32_t     rx_pin;
    bool         tx_inverted;
    bool         rx_inverted;
    bool         shorted;        /**< The line is tied to ground.                          */
    uint32_t     rise_ns;        /**< How long the line takes to come up.                  */

    /* The MCU. */
    uint32_t     tick_ns;        /**< One tick of the timer, 1000 when set up right.       */
    uint32_t     read_ns;        /**< What one look at the counter costs the CPU.          */
    uint32_t     latency_ns;     /**< From the timer to its handler.                       */
    uint32_t     jitter_ns;      /**< Up to this much more, at random.                     */
    bool         nvic_on;        /**< The timer's interrupt is enabled.                    */
    void         (*handler)(void);      /**< The timer's interrupt handler.                */
    void         (*at_tick)(void);     /**< Runs once at the next HAL_GetTick(), after it was read. */
    void         (*before_mask)(void);  /**< Runs once, just before the next __disable_irq(). */
    void         (*every_slot)(uint32_t slot); /**< Runs at each slot, counted from the reset. */

    /* What the referee saw. */
    uint64_t     now_ns;
    uint32_t     resets;
    uint32_t     slots;          /**< Since the last reset.                                */
    uint64_t     masked_max_ns;  /**< The longest time with the interrupts off.            */
    bool         lenient;        /**< Do not judge the pulses.                             */
    const char   *fault;         /**< The first rule broken, NULL while none is.           */
    uint64_t     fault_ns;       /**< By how much, or when.                                */

} bus_t;

/*
 * ****************************************************************************************************
 * Global variables
 * ****************************************************************************************************
*/

extern bus_t             bus;
extern TIM_HandleTypeDef bus_htim;
extern GPIO_TypeDef      bus_port_a;
extern GPIO_TypeDef      bus_port_b;

/*
 * ****************************************************************************************************
 * Public function prototypes
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief An empty bus on pin 5 of port A, an idle timer, and time at 0.
 */
void bus_reset(void);

/*****************************************************************************************************/
/**
 * @brief Put a device on the bus. Its serial number is made from number.
 */
bus_device_t *bus_add(uint8_t family, uint64_t number);

/*****************************************************************************************************/
/**
 * @brief Put every device at the early or the late end of every time.
 */
void bus_set_times(bool late);

/*****************************************************************************************************/
/**
 * @brief Let time pass, with the interrupts coming as they do.
 */
void bus_run_ns(uint64_t ns);

/*****************************************************************************************************/
/**
 * @brief Whether the line is low now.
 */
bool bus_line_low(void);

/*****************************************************************************************************/
/**
 * @brief The CRC-8 of a ROM code, worked out bit by bit and not as ow does it.
 */
uint8_t bus_crc8(const uint8_t *data, size_t len);

/*****************************************************************************************************/
/**
 * @brief A repeatable random number from 0 to below limit.
 */
uint32_t bus_random(uint32_t limit);

#endif /* BUS_MODEL_H */
