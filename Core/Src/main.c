/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "cmsis_os.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "Bluetooth/ble_morse.h"
#include "Encoder/encoder_tasks.h"
#include "Decoder/morse_queue.h"
#include "Decoder/morse_decoder.h"

/* The transmission subsystem's files are only compiled in once they exist in
 * Core/Inc/Transmission/, so the project builds before they are pushed. */
#if defined(__has_include)
#  if __has_include("Transmission/common.h")
#    define MORSE_HAVE_TRANSMISSION 1
#  endif
#endif
#ifndef MORSE_HAVE_TRANSMISSION
#  define MORSE_HAVE_TRANSMISSION 0
#endif

#if MORSE_HAVE_TRANSMISSION
#include "Transmission/common.h"
#include "Transmission/tx.h"
#include "Transmission/rx.h"
#include <stdbool.h>
#include <string.h>
#endif

/* 1 = run the TX/RX self-test task: sends DOT, DASH, NEXT_CHAR, SPACE back to
 * back over ultrasound and prints one result line per symbol.
 * 0 = transmission code is initialised but nothing sends (e.g. once the
 * encoder drives TX). Override with -DMORSE_SELFTEST=0. */
#ifndef MORSE_SELFTEST
#define MORSE_SELFTEST 1
#endif
#define MORSE_RUN_SELFTEST (MORSE_HAVE_TRANSMISSION && MORSE_SELFTEST)
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* A decode belongs to a sent symbol if it arrives within this long after
 * the symbol's end pulse (flight time + processing are a few ms). */
#define TX_MATCH_US          20000U
/* A sent symbol with no decode after this long is reported as lost.
 * Must stay below DOT_WIDTH so results print one symbol behind at most. */
#define TX_RESULT_TIMEOUT_US 100000U
#define TX_PENDING_LEN       8U

/* Self-test task. Realtime priority, above the encoder's AudioTask (High), so
 * nothing delays the end of a TX wait. 512 words covers log_printf/vsnprintf. */
#define TEST_TASK_PRIORITY   osPriorityRealtime
#define TEST_TASK_STACK      512U
/* While a TX wait has more than this left, the task sleeps 1 tick (<= 1 ms)
 * so other tasks run. The last stretch is busy-waited so pulses stay exact. */
#define TEST_YIELD_GUARD_US  3000U

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
DAC_HandleTypeDef hdac1;
DMA_HandleTypeDef hdma_dac1_ch1;

SPI_HandleTypeDef hspi3;

TIM_HandleTypeDef htim2;
TIM_HandleTypeDef htim7;

UART_HandleTypeDef huart1;

osThreadId defaultTaskHandle;
osThreadId UART_printHandle;
/* USER CODE BEGIN PV */
/* Received Morse tokens waiting for the decoder (Core/Src/Decoder/). */
MorseQueue morseQueue;

#if MORSE_RUN_SELFTEST
/* Symbols sent but not yet matched to a decode, oldest first. */
typedef struct { US_SYMBOL sym; uint32_t end_us; } tx_pending_t;
static tx_pending_t s_pending[TX_PENDING_LEN];
static uint8_t s_pend_head, s_pend_count;
#endif
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_TIM2_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_DAC1_Init(void);
static void MX_TIM7_Init(void);
static void MX_SPI3_Init(void);
void StartDefaultTask(void const * argument);
void StartTask02(void const * argument);

/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
#if MORSE_RUN_SELFTEST
static const char *sym_name(US_SYMBOL s)
{
  switch (s) {
    case DOT:       return "DOT";
    case DASH:      return "DASH";
    case NEXT_CHAR: return "NEXT_CHAR";
    case SPACE:     return "SPACE";
    default:        return "?";
  }
}

/* One line per symbol: what was sent, what was decoded, and the measured
 * period. tx == NULL means a decode arrived with nothing sent. rx == NULL
 * means the sent symbol was never decoded (lost). */
static void log_result(const char *tx, const rx_decoded_t *rx)
{
  if (rx == NULL) {
    log_printf("TX: %-9s  RX: ---------  LOST\r\n", tx);
    return;
  }
  const char *rx_name = sym_name(rx->symbol);
  bool mismatch = (tx == NULL) || (strcmp(tx, rx_name) != 0);
  log_printf("TX: %-9s  RX: %-9s  width: %lu.%03lu ms%s\r\n",
             tx ? tx : "---------", rx_name,
             (unsigned long)(rx->width_us / 1000U),
             (unsigned long)(rx->width_us % 1000U),
             mismatch ? "  MISMATCH" : "");
}

static const tx_pending_t *pending_oldest(void)
{
  return s_pend_count ? &s_pending[s_pend_head] : NULL;
}

static void pending_pop(void)
{
  s_pend_head = (uint8_t)((s_pend_head + 1U) % TX_PENDING_LEN);
  s_pend_count--;
}

static void pending_push(US_SYMBOL sym, uint32_t end_us)
{
  if (s_pend_count == TX_PENDING_LEN) {          /* full: oldest is lost */
    log_result(sym_name(pending_oldest()->sym), NULL);
    pending_pop();
  }
  uint8_t i = (uint8_t)((s_pend_head + s_pend_count) % TX_PENDING_LEN);
  s_pending[i].sym = sym;
  s_pending[i].end_us = end_us;
  s_pend_count++;
}

/* Print one line per sent symbol, in order. Decodes are matched to sent
 * symbols by time, so a lost symbol cannot shift the ones after it. */
static void report_results(void)
{
  const tx_pending_t *p;
  rx_decoded_t d;

  while (rx_get_decoded(&d)) {
    /* Hand the received symbol to the decoder; UART_print prints the text. */
    (void)MorseQueue_Push(&morseQueue, (uint8_t)d.symbol);

    /* Anything sent well before this decode was never received. */
    while ((p = pending_oldest()) != NULL &&
           (int32_t)(d.end_us - p->end_us) > (int32_t)TX_MATCH_US) {
      log_result(sym_name(p->sym), NULL);
      pending_pop();
    }
    p = pending_oldest();
    if (p != NULL && (int32_t)(d.end_us - p->end_us) >= 0) {
      log_result(sym_name(p->sym), &d);
      pending_pop();
    } else {
      log_result(NULL, &d);                      /* nothing was sent */
    }
  }

  while ((p = pending_oldest()) != NULL &&
         (uint32_t)(now_us() - p->end_us) > TX_RESULT_TIMEOUT_US) {
    log_result(sym_name(p->sym), NULL);
    pending_pop();
  }

  static uint32_t seen_violations;
  uint32_t v = tx_violation_count();
  if (v != seen_violations) {
    log_printf("TX: timing violation x%lu, chain restarted\r\n",
               (unsigned long)(v - seen_violations));
    seen_violations = v;
  }
}

/* Sleep instead of busy-waiting while a TX pulse is still far away, so the
 * encoder tasks get CPU time. Overrides the weak no-op in tx.c. */
void tx_wait_hook(uint32_t remaining_us)
{
  if (remaining_us > TEST_YIELD_GUARD_US && osKernelRunning()) {
    osDelay(1);
  }
}

/* Self-test: transmit the test sequence back to back at the maximum rate and
 * print one result line per symbol. tx_send_symbol() blocks (mostly asleep,
 * see tx_wait_hook) until the symbol's end pulse and keeps RX serviced;
 * everything else in this loop must take less than DOT_WIDTH. */
static void TransmissionTestTask(void const *argument)
{
  (void)argument;
  static const US_SYMBOL test_sequence[] = { DOT, DASH, NEXT_CHAR, SPACE };
  uint8_t step = 0;

  for (;;) {
    rx_listening_task();
    rx_debug_flush();       // empty unless RX_DEBUG > 0
    report_results();

    US_SYMBOL to_send = test_sequence[step];
    step = (uint8_t)((step + 1U) % (sizeof(test_sequence) / sizeof(test_sequence[0])));
    pending_push(to_send, tx_send_symbol(to_send));
  }
}

osThreadDef(txrxTest, TransmissionTestTask, TEST_TASK_PRIORITY, 0, TEST_TASK_STACK);
#endif /* MORSE_RUN_SELFTEST */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_TIM2_Init();
  MX_USART1_UART_Init();
  MX_DAC1_Init();
  MX_TIM7_Init();
  MX_SPI3_Init();
  /* USER CODE BEGIN 2 */
  MorseDecoder_Init();
  MorseQueue_Init(&morseQueue);

#if MORSE_HAVE_TRANSMISSION
  common_init();      // DWT cycle counter for delay_us()
  rx_init();          // starts TIM2 input capture (must come before tx_init)
  tx_init();

  log_printf("morse32 pulse test started\r\n");
#endif

  /* USER CODE END 2 */

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  /* add queues, ... */
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* definition and creation of defaultTask */
  osThreadDef(defaultTask, StartDefaultTask, osPriorityNormal, 0, 128);
  defaultTaskHandle = osThreadCreate(osThread(defaultTask), NULL);

  /* definition and creation of UART_print */
  osThreadDef(UART_print, StartTask02, osPriorityHigh, 0, 512);
  UART_printHandle = osThreadCreate(osThread(UART_print), NULL);

  /* USER CODE BEGIN RTOS_THREADS */
  /* Encoding subsystem (TX board): creates KeyTask, AudioTask and TxTask
   * plus their queues, and starts the speaker hardware (Core/Src/Encoder/).
   * TODO (team): only call this in TX mode once the TX/RX mode switch exists. */
  Encoder_Init();

  /* BLE output (Core/Src/Bluetooth/, docs/ble/README.md): the only task that
   * touches SPI3 and the BLE module. Decoded letters reach it through
   * BLE_Morse_SendLetter() in StartTask02. */
  osThreadDef(bleTask, BLE_Morse_Task, osPriorityAboveNormal, 0, 512);
  if (osThreadCreate(osThread(bleTask), NULL) == NULL) {
    Error_Handler();
  }

#if MORSE_RUN_SELFTEST
  /* Ultrasonic TX/RX self-test (see TransmissionTestTask). */
  if (osThreadCreate(osThread(txrxTest), NULL) == NULL) {
    Error_Handler();
  }
#endif
  /* USER CODE END RTOS_THREADS */

  /* Start scheduler */
  osKernelStart();

  /* We should never get here as control is now taken by the scheduler */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_MSI;
  RCC_OscInitStruct.MSIState = RCC_MSI_ON;
  RCC_OscInitStruct.MSICalibrationValue = 0;
  RCC_OscInitStruct.MSIClockRange = RCC_MSIRANGE_6;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_MSI;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 60;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief DAC1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_DAC1_Init(void)
{

  /* USER CODE BEGIN DAC1_Init 0 */

  /* USER CODE END DAC1_Init 0 */

  DAC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN DAC1_Init 1 */

  /* USER CODE END DAC1_Init 1 */

  /** DAC Initialization
  */
  hdac1.Instance = DAC1;
  if (HAL_DAC_Init(&hdac1) != HAL_OK)
  {
    Error_Handler();
  }

  /** DAC channel OUT1 config
  */
  sConfig.DAC_SampleAndHold = DAC_SAMPLEANDHOLD_DISABLE;
  sConfig.DAC_Trigger = DAC_TRIGGER_T7_TRGO;
  sConfig.DAC_HighFrequency = DAC_HIGH_FREQUENCY_INTERFACE_MODE_ABOVE_80MHZ;
  sConfig.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
  sConfig.DAC_ConnectOnChipPeripheral = DAC_CHIPCONNECT_DISABLE;
  sConfig.DAC_UserTrimming = DAC_TRIMMING_FACTORY;
  if (HAL_DAC_ConfigChannel(&hdac1, &sConfig, DAC_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN DAC1_Init 2 */

  /* USER CODE END DAC1_Init 2 */

}

/**
  * @brief SPI3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI3_Init(void)
{

  /* USER CODE BEGIN SPI3_Init 0 */

  /* USER CODE END SPI3_Init 0 */

  /* USER CODE BEGIN SPI3_Init 1 */

  /* USER CODE END SPI3_Init 1 */
  /* SPI3 parameter configuration*/
  hspi3.Instance = SPI3;
  hspi3.Init.Mode = SPI_MODE_MASTER;
  hspi3.Init.Direction = SPI_DIRECTION_2LINES;
  hspi3.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi3.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi3.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi3.Init.NSS = SPI_NSS_SOFT;
  hspi3.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16;
  hspi3.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi3.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi3.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi3.Init.CRCPolynomial = 7;
  hspi3.Init.CRCLength = SPI_CRC_LENGTH_DATASIZE;
  hspi3.Init.NSSPMode = SPI_NSS_PULSE_ENABLE;
  if (HAL_SPI_Init(&hspi3) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI3_Init 2 */

  /* USER CODE END SPI3_Init 2 */

}

/**
  * @brief TIM2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM2_Init(void)
{

  /* USER CODE BEGIN TIM2_Init 0 */

  /* USER CODE END TIM2_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_IC_InitTypeDef sConfigIC = {0};

  /* USER CODE BEGIN TIM2_Init 1 */

  /* USER CODE END TIM2_Init 1 */
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 119;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 4294967295;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_IC_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigIC.ICPolarity = TIM_INPUTCHANNELPOLARITY_BOTHEDGE;
  sConfigIC.ICSelection = TIM_ICSELECTION_DIRECTTI;
  sConfigIC.ICPrescaler = TIM_ICPSC_DIV1;
  sConfigIC.ICFilter = 0;
  if (HAL_TIM_IC_ConfigChannel(&htim2, &sConfigIC, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM2_Init 2 */
  /* Echo input filter: 8 samples at fDTS/32 (~2 us at 120 MHz). Rejects
   * spikes without changing pulse widths. Set here so CubeMX regen keeps it. */
  sConfigIC.ICFilter = 0xF;
  if (HAL_TIM_IC_ConfigChannel(&htim2, &sConfigIC, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }

  /* USER CODE END TIM2_Init 2 */

}

/**
  * @brief TIM7 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM7_Init(void)
{

  /* USER CODE BEGIN TIM7_Init 0 */

  /* USER CODE END TIM7_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM7_Init 1 */

  /* USER CODE END TIM7_Init 1 */
  htim7.Instance = TIM7;
  htim7.Init.Prescaler = 0;
  htim7.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim7.Init.Period = 2499;
  htim7.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim7) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim7, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM7_Init 2 */

  /* USER CODE END TIM7_Init 2 */

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  huart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart1.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetTxFifoThreshold(&huart1, UART_TXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetRxFifoThreshold(&huart1, UART_RXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_DisableFifoMode(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMAMUX1_CLK_ENABLE();
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Channel1_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 5, 0);
  HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_0, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_14, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_14, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(BLE_RST_GPIO_Port, BLE_RST_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(BLE_CS_GPIO_Port, BLE_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(SUBGHZ_CS_GPIO_Port, SUBGHZ_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(WIFI_CS_GPIO_Port, WIFI_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin : BLE_IRQ_Pin */
  GPIO_InitStruct.Pin = BLE_IRQ_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_PULLDOWN;
  HAL_GPIO_Init(BLE_IRQ_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : MORSE_KEY_Pin */
  GPIO_InitStruct.Pin = MORSE_KEY_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING_FALLING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(MORSE_KEY_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : PC0 */
  GPIO_InitStruct.Pin = GPIO_PIN_0;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pin : PB14 */
  GPIO_InitStruct.Pin = GPIO_PIN_14;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : PD14 */
  GPIO_InitStruct.Pin = GPIO_PIN_14;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

  /*Configure GPIO pin : BLE_RST_Pin */
  GPIO_InitStruct.Pin = BLE_RST_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(BLE_RST_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : BLE_CS_Pin */
  GPIO_InitStruct.Pin = BLE_CS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  HAL_GPIO_Init(BLE_CS_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : SUBGHZ_CS_Pin */
  GPIO_InitStruct.Pin = SUBGHZ_CS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(SUBGHZ_CS_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : WIFI_CS_Pin */
  GPIO_InitStruct.Pin = WIFI_CS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(WIFI_CS_GPIO_Port, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(EXTI9_5_IRQn, 5, 0);
  HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);

  HAL_NVIC_SetPriority(EXTI15_10_IRQn, 5, 0);
  HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
/**
  * @brief  EXTI callback, shared by every GPIO interrupt in the project.
  * @note   Interrupt context: it only forwards the edge to the encoder.
  *         TEMPORARY: the Morse key is the blue user button (PC13). To move
  *         it, put the CubeMX user label MORSE_KEY on the new pin (GPIO_EXTIx,
  *         both edges, pull-up, NVIC priority 5); no encoder code changes.
  */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  Encoder_EXTI_Callback(GPIO_Pin);
}
/* USER CODE END 4 */

/* USER CODE BEGIN Header_StartDefaultTask */
/**
  * @brief  Function implementing the defaultTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_StartDefaultTask */
void StartDefaultTask(void const * argument)
{
  /* USER CODE BEGIN 5 */
  /* Infinite loop */
  for(;;)
  {
    osDelay(1);
  }
  /* USER CODE END 5 */
}

/* USER CODE BEGIN Header_StartTask02 */
/**
* @brief Function implementing the UART_print thread.
* @param argument: Not used
* @retval None
*/
/* USER CODE END Header_StartTask02 */
void StartTask02(void const * argument)
{
  /* USER CODE BEGIN StartTask02 */
    char decodedChar;
    char wordBuffer[DECODED_BUFFER_SIZE];
    uint8_t wordIndex = 0;
  /* Infinite loop */
  for(;;)
  {
    osDelay(1);
    if (MorseDecoder_ReadChar(&decodedChar))
    {
        BLE_Morse_SendLetter(decodedChar);   /* queued; sent once a phone subscribes */

        if (decodedChar == ' ')
        {
            /* End of the test word: write decoded output over USART1. */
            if (wordIndex > 0)
            {
                if (HAL_UART_Transmit(&huart1,
                                      (uint8_t *)wordBuffer,
                                      wordIndex,
                                      HAL_MAX_DELAY) != HAL_OK)
                {
                  Error_Handler();
                }

                if (HAL_UART_Transmit(&huart1,
                                      (uint8_t *)"\r\n",
                                      2,
                                      HAL_MAX_DELAY) != HAL_OK)
                {
                  Error_Handler();
                }

                wordIndex = 0;
            }
        }
        else
        {
            /* Add a decoded character to the current test word. */
            if (wordIndex < sizeof(wordBuffer) - 1)
            {
                wordBuffer[wordIndex++] = decodedChar;
            }
        }
    }
  }
  /* USER CODE END StartTask02 */
}

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM6 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM6)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

  /* USER CODE END Callback 1 */
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
