/**
 * @file        bus_model.c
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
 */

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include "bus_model.h"
#include <string.h>

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

/* The world moves on in steps of this much. */
#define STEP_NS             200U

#define US(x)               ((uint64_t)(x) * 1000U)

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief What a device is doing.
 */
enum
{
    DEV_IDLE = 0, /**< Not spoken to. Waits for a reset.      */
    DEV_RESET,    /**< Has seen a reset pulse, not over yet.  */
    DEV_PRESENCE, /**< Answers the reset.                     */
    DEV_ROM,      /**< Takes the ROM command.                 */
    DEV_MATCH,    /**< Compares a ROM code with its own.      */
    DEV_SEARCH,   /**< Takes part in a search.                */
    DEV_FUNCTION, /**< Spoken to, and takes its command.      */
    DEV_READ,     /**< Sends its memory.                      */
    DEV_WRITE,    /**< Fills its memory.                      */
};

/*
 * ****************************************************************************************************
 * Global variables
 * ****************************************************************************************************
*/

bus_t             bus;
TIM_HandleTypeDef bus_htim;
GPIO_TypeDef      bus_port_a;
GPIO_TypeDef      bus_port_b;

static TIM_TypeDef timer;
static uint64_t    timer_ns;      /* Since the timer's last tick.                  */
static uint32_t    timer_arr;     /* The ARR in use, an older one with ARPE set.   */
static bool        irq_line;      /* The timer asks for its interrupt.             */
static bool        irq_pending;   /* The NVIC has noted that.                      */
static bool        irq_active;    /* The handler runs.                             */
static uint64_t    irq_at;        /* When the handler gets to start.               */
static uint32_t    primask;
static uint64_t    masked_since;
static uint32_t    random_state;

static bool        line_low;
static uint64_t    line_fell;
static uint64_t    line_rose;
static uint64_t    pulled_last;   /* When anything last pulled the line low.       */
static bool        master_low;
static uint64_t    master_fell;
static bool        after_reset;   /* The master's last pulse was a reset.          */
static uint64_t    reset_over;
static bool        any_pulse;

/*
 * ****************************************************************************************************
 * Private function prototypes
 * ****************************************************************************************************
*/

static void     fault(const char *what, uint64_t by);
static void     step_pins(void);
static void     step_master(bool low);
static void     step_line(void);
static void     step_device(bus_device_t *dev, bool fell, bool rose);
static void     device_slot(bus_device_t *dev);
static void     device_bit(bus_device_t *dev, bool bit);
static void     step_timer(uint32_t ns);
static void     step_interrupt(void);

/*
 * ****************************************************************************************************
 * Public function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief An empty bus on pin 5 of port A, an idle timer, and time at 0.
 */
void bus_reset(void)
{
    (void)memset(&bus, 0, sizeof(bus));
    (void)memset(&timer, 0, sizeof(timer));
    (void)memset(&bus_port_a, 0, sizeof(bus_port_a));
    (void)memset(&bus_port_b, 0, sizeof(bus_port_b));

    /* As CubeMX may leave it: ARR preloaded, and a stale update flag. */
    timer.CR1          = TIM_CR1_ARPE;
    timer.SR           = TIM_FLAG_UPDATE;
    timer.ARR          = 0xFFFFU;
    bus_htim.Instance  = &timer;

    bus.tx_port    = &bus_port_a;
    bus.rx_port    = &bus_port_a;
    bus.tx_pin     = GPIO_PIN_5;
    bus.rx_pin     = GPIO_PIN_5;
    bus.rise_ns    = 1000U;
    bus.tick_ns    = 1000U;
    bus.read_ns    = 200U;
    bus.latency_ns = 1000U;
    bus.nvic_on    = true;

    /* Pins CubeMX has set high stay high. */
    bus_port_a.ODR = 0xFFFFU;

    timer_ns     = 0U;
    timer_arr    = timer.ARR;
    irq_line     = false;
    irq_pending  = false;
    irq_active   = false;
    irq_at       = 0U;
    primask      = 0U;
    masked_since = 0U;
    random_state = 0x2545F491U;

    line_low    = false;
    line_fell   = 0U;
    line_rose   = 0U;
    pulled_last = 0U;
    master_low  = false;
    master_fell = 0U;
    after_reset = false;
    reset_over  = 0U;
    any_pulse   = false;

    /* The input register shows the line from the start. */
    step_line();
}

/*****************************************************************************************************/
/**
 * @brief Put a device on the bus. Its serial number is made from number.
 */
bus_device_t *bus_add(uint8_t family, uint64_t number)
{
    bus_device_t *dev = &bus.device[bus.devices];

    bus.devices++;
    (void)memset(dev, 0, sizeof(*dev));

    dev->rom[0] = family;

    for (uint32_t i = 0U; i < 6U; i++)
    {
        dev->rom[1U + i] = (uint8_t)(number >> (8U * i));
    }

    dev->rom[7]         = bus_crc8(dev->rom, 7U);
    dev->presence_after = 30U;
    dev->presence_for   = 120U;
    dev->sample_at      = 30U;
    dev->hold_0         = 30U;

    for (uint32_t i = 0U; i < BUS_MEMORY; i++)
    {
        dev->memory[i] = (uint8_t)((i * 37U) + number + 1U);
    }

    return dev;
}

/*****************************************************************************************************/
/**
 * @brief Put every device at the early or the late end of every time.
 */
void bus_set_times(bool late)
{
    for (size_t i = 0U; i < bus.devices; i++)
    {
        bus.device[i].presence_after = late ? 60U : 15U;
        bus.device[i].presence_for   = late ? 240U : 60U;
        bus.device[i].sample_at      = late ? 60U : 15U;
        bus.device[i].hold_0         = late ? 60U : 15U;
    }
}

/*****************************************************************************************************/
/**
 * @brief Let time pass, with the interrupts coming as they do.
 */
void bus_run_ns(uint64_t ns)
{
    while (ns > 0U)
    {
        uint32_t step = (ns < STEP_NS) ? (uint32_t)ns : STEP_NS;

        ns         -= step;
        bus.now_ns += step;

        step_pins();
        step_line();
        step_timer(step);
        step_interrupt();
    }
}

/*****************************************************************************************************/
/**
 * @brief Whether the line is low now.
 */
bool bus_line_low(void)
{
    /* With what has just been written to the pins. */
    step_pins();
    step_line();

    return line_low;
}

/*****************************************************************************************************/
/**
 * @brief The CRC-8 of a ROM code, worked out bit by bit and not as ow does it.
 */
uint8_t bus_crc8(const uint8_t *data, size_t len)
{
    /* The shift register the datasheets draw: eight cells, and the new bit goes
       in at the first, the fifth and the sixth. */
    uint8_t cell[8] = { 0U };
    uint8_t crc     = 0U;

    for (size_t i = 0U; i < (len * 8U); i++)
    {
        uint8_t in = (uint8_t)(((data[i / 8U] >> (i % 8U)) & 1U) ^ cell[7]);

        cell[7] = cell[6];
        cell[6] = cell[5];
        cell[5] = cell[4] ^ in;
        cell[4] = cell[3] ^ in;
        cell[3] = cell[2];
        cell[2] = cell[1];
        cell[1] = cell[0];
        cell[0] = in;
    }

    /* The last cell goes out first, as the lowest bit. */
    for (uint32_t i = 0U; i < 8U; i++)
    {
        crc = (uint8_t)(crc | (cell[7U - i] << i));
    }

    return crc;
}

/*****************************************************************************************************/
/**
 * @brief A repeatable random number from 0 to below limit.
 */
uint32_t bus_random(uint32_t limit)
{
    random_state ^= random_state << 13U;
    random_state ^= random_state >> 17U;
    random_state ^= random_state << 5U;

    return (limit > 0U) ? (random_state % limit) : 0U;
}

/*
 * ****************************************************************************************************
 * The stub HAL
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief The timer's counter, after the time it takes to read it.
 */
uint32_t bus_counter(const TIM_HandleTypeDef *htim)
{
    bus_run_ns(bus.read_ns);

    return htim->Instance->CNT;
}

/*****************************************************************************************************/
/**
 * @brief The current tick, from the model's clock.
 */
uint32_t HAL_GetTick(void)
{
    uint32_t now = (uint32_t)(bus.now_ns / 1000000U);

    if (bus.at_tick != NULL)
    {
        void (*hook)(void) = bus.at_tick;

        bus.at_tick = NULL;
        hook();
    }

    return now;
}

/*****************************************************************************************************/
/**
 * @brief PRIMASK, 1 while every interrupt is masked.
 */
uint32_t __get_PRIMASK(void)
{
    return primask;
}

/*****************************************************************************************************/
/**
 * @brief Set PRIMASK.
 */
void __set_PRIMASK(uint32_t priMask)
{
    if ((primask != 0U) && (priMask == 0U))
    {
        uint64_t masked = bus.now_ns - masked_since;

        bus.masked_max_ns = (masked > bus.masked_max_ns) ? masked : bus.masked_max_ns;
    }

    primask = priMask;
}

/*****************************************************************************************************/
/**
 * @brief Mask every interrupt.
 */
void __disable_irq(void)
{
    /* Up to here another thread, or an interrupt, may still get in. */
    if (bus.before_mask != NULL)
    {
        void (*hook)(void) = bus.before_mask;

        bus.before_mask = NULL;
        hook();
    }

    if (primask == 0U)
    {
        masked_since = bus.now_ns;
    }

    primask = 1U;
}

/*
 * ****************************************************************************************************
 * Private function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Note the first rule the master breaks.
 */
static void fault(const char *what, uint64_t by)
{
    if ((bus.fault == NULL) && !bus.lenient)
    {
        bus.fault    = what;
        bus.fault_ns = by;
    }
}

/*****************************************************************************************************/
/**
 * @brief Take what was written to BSRR over to the pins.
 */
static void step_pins(void)
{
    uint32_t word = bus.tx_port->BSRR;
    bool     high = false;

    if ((word & ~(bus.tx_pin | (bus.tx_pin << 16U))) != 0U)
    {
        fault("a pin that is not the bus's was written", word);
    }

    /* The high half clears, the low half sets. */
    bus.tx_port->ODR  = (bus.tx_port->ODR & ~(word >> 16U)) | (word & 0xFFFFU);
    bus.tx_port->BSRR = 0U;

    high = ((bus.tx_port->ODR & bus.tx_pin) != 0U);
    step_master(high == bus.tx_inverted);
}

/*****************************************************************************************************/
/**
 * @brief Judge the master's pulses by the datasheets.
 */
static void step_master(bool low)
{
    if (low && !master_low)
    {
        if (any_pulse && after_reset && ((bus.now_ns - reset_over) < US(480)))
        {
            fault("a slot less than 480 us after a reset", bus.now_ns - reset_over);
        }

        if (any_pulse && !after_reset && ((bus.now_ns - master_fell) < US(61)))
        {
            fault("a slot shorter than 60 us and 1 to recover", bus.now_ns - master_fell);
        }

        if (any_pulse && !bus.shorted && (line_low || ((bus.now_ns - line_rose) < US(1))))
        {
            fault("a slot before the line was high for 1 us", bus.now_ns - line_rose);
        }

        master_fell = bus.now_ns;
        any_pulse   = true;

        if (bus.every_slot != NULL)
        {
            bus.every_slot(bus.slots);
        }

        /* Back to 0 when it turns out to be a reset. */
        bus.slots++;
    }

    if (!low && master_low)
    {
        uint64_t width = bus.now_ns - master_fell;

        after_reset = (width >= US(480));

        if (after_reset)
        {
            reset_over = bus.now_ns;
            bus.resets++;
            bus.slots = 0U;

            if (width > US(640))
            {
                fault("a reset longer than 640 us", width);
            }
        }
        else if ((width >= US(60)) && (width <= US(120)))
        {
            /* A 0. */
        }
        else if ((width >= US(1)) && (width <= US(15)))
        {
            /* A 1, or a slot that reads. */
        }
        else
        {
            fault("a pulse that is neither a 0, a 1 nor a reset", width);
        }
    }

    master_low = low;
}

/*****************************************************************************************************/
/**
 * @brief Work out the line from everyone who pulls it, and let the devices see it.
 */
static void step_line(void)
{
    bool was  = line_low;
    bool pull = master_low || bus.shorted;

    for (size_t i = 0U; i < bus.devices; i++)
    {
        pull = pull || (bus.device[i].pulling && !bus.device[i].gone);
    }

    if (pull)
    {
        pulled_last = bus.now_ns;
        line_low    = true;
    }
    else if ((bus.now_ns - pulled_last) >= bus.rise_ns)
    {
        line_low = false;
    }
    else
    {
        /* On its way up, and still read as low. */
    }

    if (line_low && !was)
    {
        line_fell = bus.now_ns;
    }

    if (!line_low && was)
    {
        line_rose = bus.now_ns;
    }

    for (size_t i = 0U; i < bus.devices; i++)
    {
        if (!bus.device[i].gone)
        {
            step_device(&bus.device[i], (line_low && !was), (!line_low && was));
        }
    }

    /* The other pins of the port do as they please. */
    bus.rx_port->IDR = (bus_random(0x10000U) & ~bus.rx_pin) |
                       ((line_low == bus.rx_inverted) ? bus.rx_pin : 0U);
}

/*****************************************************************************************************/
/**
 * @brief Let one device see the line and act on it.
 */
static void step_device(bus_device_t *dev, bool fell, bool rose)
{
    /* A device that still answers one reset does not see the next one begin. */
    if (fell || (dev->state == DEV_PRESENCE))
    {
        dev->fell = bus.now_ns;
    }

    if (line_low && ((bus.now_ns - dev->fell) >= US(480)))
    {
        /* A reset, whatever the device was doing. */
        dev->state      = DEV_RESET;
        dev->pulling    = false;
        dev->sample_due = false;
    }
    else if (dev->state == DEV_RESET)
    {
        if (rose)
        {
            dev->rose  = bus.now_ns;
            dev->state = DEV_PRESENCE;
        }
    }
    else if (dev->state == DEV_PRESENCE)
    {
        uint64_t since = bus.now_ns - dev->rose;

        dev->pulling = (since >= US(dev->presence_after)) &&
                       (since < US(dev->presence_after + dev->presence_for));

        if (since >= US(dev->presence_after + dev->presence_for))
        {
            dev->state   = DEV_ROM;
            dev->bit     = 0U;
            dev->byte_in = 0U;
        }
    }
    else if (dev->state != DEV_IDLE)
    {
        uint64_t since = bus.now_ns - dev->fell;

        if (fell)
        {
            device_slot(dev);
        }

        /* A 0 is held, and then let go. */
        if (dev->pulling && (since >= US(dev->hold_0)))
        {
            dev->pulling = false;
        }

        if (dev->sample_due && (since >= US(dev->sample_at)))
        {
            dev->sample_due = false;
            device_bit(dev, !line_low);
        }
    }
    else
    {
        dev->pulling = false;
    }
}

/*****************************************************************************************************/
/**
 * @brief A slot begins: send a bit, or get ready to take one.
 */
static void device_slot(bus_device_t *dev)
{
    bool own = false;

    dev->sending = false;

    if ((dev->state == DEV_SEARCH) && (dev->phase < 2U))
    {
        /* Its bit, and then the opposite of it. */
        own          = ((dev->rom[dev->bit / 8U] >> (dev->bit % 8U)) & 1U) != 0U;
        dev->bit_out = (dev->phase == 0U) ? own : !own;
        dev->sending = true;
        dev->phase++;
    }
    else if (dev->state == DEV_READ)
    {
        /* Past the end of its memory it lets the line go, which reads as 1. */
        dev->bit_out = (dev->at >= BUS_MEMORY) ||
                       (((dev->memory[dev->at] >> dev->bit) & 1U) != 0U);
        dev->sending = true;
        dev->bit++;

        if (dev->bit == 8U)
        {
            dev->bit = 0U;
            dev->at++;
        }
    }
    else
    {
        /* The master sends. */
    }

    dev->pulling    = dev->sending && !dev->bit_out;
    dev->sample_due = !dev->sending;
}

/*****************************************************************************************************/
/**
 * @brief Take one bit from the master.
 */
static void device_bit(bus_device_t *dev, bool bit)
{
    bool own = ((dev->rom[(dev->bit / 8U) % 8U] >> (dev->bit % 8U)) & 1U) != 0U;

    if (dev->state == DEV_MATCH)
    {
        dev->match = dev->match && (bit == own);
        dev->bit++;

        if (dev->bit == 64U)
        {
            dev->state = dev->match ? DEV_FUNCTION : DEV_IDLE;
            dev->bit   = 0U;
        }
    }
    else if (dev->state == DEV_SEARCH)
    {
        /* The master's choice. With the other bit, out until the next reset. */
        dev->phase = 0U;
        dev->bit++;

        if (bit != own)
        {
            dev->state = DEV_IDLE;
        }
        else if (dev->bit == 64U)
        {
            dev->state = DEV_FUNCTION;
            dev->bit   = 0U;
        }
        else
        {
            /* Still in. */
        }
    }
    else
    {
        dev->byte_in = (uint8_t)((dev->byte_in >> 1U) | (bit ? 0x80U : 0U));
        dev->bit++;

        if (dev->bit == 8U)
        {
            uint8_t byte = dev->byte_in;

            dev->bit = 0U;

            if (dev->state == DEV_ROM)
            {
                dev->state = (byte == 0x55U) ? DEV_MATCH :
                             (byte == 0xCCU) ? DEV_FUNCTION :
                             (byte == 0xF0U) ? DEV_SEARCH : DEV_IDLE;
                dev->match = true;
                dev->phase = 0U;
            }
            else if (dev->state == DEV_FUNCTION)
            {
                dev->state   = (byte == BUS_READ_MEMORY) ? DEV_READ :
                               (byte == BUS_WRITE_MEMORY) ? DEV_WRITE : DEV_IDLE;
                dev->at      = 0U;
                dev->written = 0U;
            }
            else if (dev->written < BUS_MEMORY)
            {
                dev->memory[dev->written] = byte;
                dev->written++;
            }
            else
            {
                /* Full. */
            }
        }
    }
}

/*****************************************************************************************************/
/**
 * @brief Let the timer count.
 */
static void step_timer(uint32_t ns)
{
    /* With ARPE set a new ARR waits for the next update, as on the chip. */
    if ((timer.CR1 & TIM_CR1_ARPE) == 0U)
    {
        timer_arr = timer.ARR;
    }

    if ((timer.CR1 & TIM_CR1_CEN) != 0U)
    {
        timer_ns += ns;
    }

    while ((timer_ns >= bus.tick_ns) && ((timer.CR1 & TIM_CR1_CEN) != 0U))
    {
        bool update = false;

        timer_ns -= bus.tick_ns;

        if ((timer.CR1 & TIM_CR1_DIR) != 0U)
        {
            update    = (timer.CNT == 0U);
            timer.CNT = update ? timer_arr : (timer.CNT - 1U);
        }
        else
        {
            /* It counts up to ARR, so one that is already past it goes on to the
               end of its 16 bits. */
            update    = (timer.CNT == timer_arr);
            timer.CNT = update ? 0U : ((timer.CNT + 1U) & 0xFFFFU);
        }

        if (update)
        {
            timer.SR  |= TIM_FLAG_UPDATE;
            timer_arr = timer.ARR;

            if ((timer.CR1 & TIM_CR1_OPM) != 0U)
            {
                timer.CR1 &= ~TIM_CR1_CEN;
            }
        }
    }
}

/*****************************************************************************************************/
/**
 * @brief Run the timer's interrupt handler when its time has come.
 */
static void step_interrupt(void)
{
    bool asks = ((timer.SR & TIM_FLAG_UPDATE) != 0U) && ((timer.DIER & TIM_IT_UPDATE) != 0U);

    /* The NVIC keeps a request in mind, also after the timer has taken it back. */
    if (asks && !irq_pending && (!irq_line || !irq_active))
    {
        irq_pending = true;
        irq_at      = bus.now_ns + bus.latency_ns + bus_random(bus.jitter_ns);
    }

    irq_line = asks;

    if (irq_pending && bus.nvic_on && !irq_active && (primask == 0U) && (bus.now_ns >= irq_at))
    {
        irq_pending = false;
        irq_active  = true;

        /* As HAL_TIM_IRQHandler() does: the flag is cleared, then the callback
           runs. No flag, no callback. */
        if ((timer.SR & TIM_FLAG_UPDATE) != 0U)
        {
            timer.SR &= ~TIM_FLAG_UPDATE;

            if (bus.handler != NULL)
            {
                bus.handler();
            }
        }

        irq_active = false;
    }
}
