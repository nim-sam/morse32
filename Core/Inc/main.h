/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32l4xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */
#define TX_TRIG_Pin 		GPIO_PIN_14	// PD14 (GPIO_OUT) 	--> D2
#define TX_TRIG_GPIO_Port 	GPIOD
#define RX_TRIG_Pin 		GPIO_PIN_0 	// PC0 (GPIO_OUT) 	--> A5
#define RX_TRIG_GPIO_Port 	GPIOC
#define ECHO_RX_Pin       	GPIO_PIN_15	// PA15 (TIM2)		--> D9
#define ECHO_RX_GPIO_Port 	GPIOA
/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define BLE_IRQ_Pin GPIO_PIN_6
#define BLE_IRQ_GPIO_Port GPIOE
#define BLE_IRQ_EXTI_IRQn EXTI9_5_IRQn
#define MORSE_KEY_Pin GPIO_PIN_13
#define MORSE_KEY_GPIO_Port GPIOC
#define MORSE_KEY_EXTI_IRQn EXTI15_10_IRQn
#define BLE_RST_Pin GPIO_PIN_8
#define BLE_RST_GPIO_Port GPIOA
#define BLE_CS_Pin GPIO_PIN_13
#define BLE_CS_GPIO_Port GPIOD
#define SUBGHZ_CS_Pin GPIO_PIN_5
#define SUBGHZ_CS_GPIO_Port GPIOB
#define WIFI_CS_Pin GPIO_PIN_0
#define WIFI_CS_GPIO_Port GPIOE

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
