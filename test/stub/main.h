/**
 * @file        main.h
 * @brief       Host stub standing in for the CubeMX generated main.h and the HAL.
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
 * @note        This file exists only so the library can be compiled and tested
 *              on a PC. It is not part of the shipped library, and it is never
 *              on the include path of a real STM32 build. The registers here
 *              are plain memory, and bus_model.c plays the timer, the pins and
 *              the devices over them.
 */

#ifndef MAIN_H
#define MAIN_H

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdint.h>

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

/* CMSIS spells volatile this way. */
#define __IO                    volatile

/* As the HAL defines it with USE_FULL_ASSERT set, so the tests see a NULL
   argument stopped. The tests define assert_failed(). */
#define assert_param(expr)      ((expr) ? (void)0U : assert_failed((uint8_t *)__FILE__, __LINE__))

#define HAL_MAX_DELAY           0xFFFFFFFFU

#define GPIO_PIN_3              ((uint16_t)0x0008U)
#define GPIO_PIN_5              ((uint16_t)0x0020U)
#define GPIO_PIN_15             ((uint16_t)0x8000U)

/* The timer's bits, where every STM32 has them. */
#define TIM_CR1_CEN             0x0001U
#define TIM_CR1_URS             0x0004U
#define TIM_CR1_OPM             0x0008U
#define TIM_CR1_DIR             0x0010U
#define TIM_CR1_ARPE            0x0080U
#define TIM_FLAG_UPDATE         0x0001U
#define TIM_IT_UPDATE           0x0001U

/* The HAL's own macros, but the counter: reading it takes the CPU some time, and
   the model moves its clock on by that much. */
#define __HAL_TIM_ENABLE(h)             ((h)->Instance->CR1 |= TIM_CR1_CEN)
#define __HAL_TIM_ENABLE_IT(h, it)      ((h)->Instance->DIER |= (it))
#define __HAL_TIM_CLEAR_FLAG(h, flag)   ((h)->Instance->SR = ~(uint32_t)(flag))
#define __HAL_TIM_SET_COUNTER(h, value) ((h)->Instance->CNT = (value))
#define __HAL_TIM_SET_AUTORELOAD(h, value) \
    do                                     \
    {                                      \
        (h)->Instance->ARR = (value);      \
        (h)->Init.Period   = (value);      \
    }                                      \
    while (0)
#define __HAL_TIM_GET_COUNTER(h)        bus_counter(h)

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief A GPIO port.
 */
typedef struct
{
    __IO uint32_t IDR;
    __IO uint32_t ODR;
    __IO uint32_t BSRR;

} GPIO_TypeDef;

/*****************************************************************************************************/
/**
 * @brief A timer.
 */
typedef struct
{
    __IO uint32_t CR1;
    __IO uint32_t DIER;
    __IO uint32_t SR;
    __IO uint32_t CNT;
    __IO uint32_t ARR;

} TIM_TypeDef;

/*****************************************************************************************************/
/**
 * @brief The part of the HAL's timer settings ow changes.
 */
typedef struct
{
    uint32_t Period;

} TIM_Base_InitTypeDef;

/*****************************************************************************************************/
/**
 * @brief The HAL's handle of a timer.
 */
typedef struct
{
    TIM_TypeDef          *Instance;
    TIM_Base_InitTypeDef Init;

} TIM_HandleTypeDef;

/*
 * ****************************************************************************************************
 * Public function prototypes
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Where a failed assert_param lands. The tests define it.
 */
void assert_failed(uint8_t *file, uint32_t line);

/*****************************************************************************************************/
/**
 * @brief The current tick, from the model's clock.
 */
uint32_t HAL_GetTick(void);

/*****************************************************************************************************/
/**
 * @brief For the real osal only, when CI compiles ow against it. The tests never call it.
 */
void HAL_Delay(uint32_t Delay);

/*****************************************************************************************************/
/**
 * @brief For the real osal only, when CI compiles ow against it. The tests never call it.
 */
uint32_t __get_IPSR(void);

/*****************************************************************************************************/
/**
 * @brief The timer's counter, after the time it takes to read it.
 */
uint32_t bus_counter(const TIM_HandleTypeDef *htim);

/*****************************************************************************************************/
/**
 * @brief PRIMASK, 1 while every interrupt is masked.
 */
uint32_t __get_PRIMASK(void);

/*****************************************************************************************************/
/**
 * @brief Set PRIMASK.
 */
void __set_PRIMASK(uint32_t priMask);

/*****************************************************************************************************/
/**
 * @brief Mask every interrupt.
 */
void __disable_irq(void);

#endif /* MAIN_H */
