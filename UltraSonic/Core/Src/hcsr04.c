#include "hcsr04.h"

/* Speed of sound: 343 m/s → 0.0343 cm/µs → half-trip = /58 */
#define SOUND_CM_PER_US     (1.0f / 58.0f)

/* Timeout in microseconds (≈38 ms → sensor's own "no echo" signal) */
#define ECHO_TIMEOUT_US     38000U

static volatile uint32_t captureRising  = 0;
static volatile uint32_t captureFalling = 0;
static volatile uint8_t  echoReceived   = 0;
static volatile uint8_t  waitingRising  = 1;

/* ── Internal helpers ── */
static void TRIG_High(void) { HAL_GPIO_WritePin(HCSR04_TRIG_PORT, HCSR04_TRIG_PIN, GPIO_PIN_SET);   }
static void TRIG_Low(void)  { HAL_GPIO_WritePin(HCSR04_TRIG_PORT, HCSR04_TRIG_PIN, GPIO_PIN_RESET); }

/**
 * Busy-wait using the capture timer counter (1 µs resolution).
 * Only call when the timer is running.
 */
static void DelayUs(uint32_t us)
{
    uint32_t start = __HAL_TIM_GET_COUNTER(&HCSR04_TIM);
    while ((__HAL_TIM_GET_COUNTER(&HCSR04_TIM) - start) < us);
}

/* ── Public API ── */

void HCSR04_Init(void)
{
    /* Configure input capture: rising edge first */
    TIM_IC_InitTypeDef ic = {0};
    ic.ICPolarity  = TIM_ICPOLARITY_RISING;
    ic.ICSelection = TIM_ICSELECTION_DIRECTTI;
    ic.ICPrescaler = TIM_ICPSC_DIV1;
    ic.ICFilter    = 0;
    HAL_TIM_IC_ConfigChannel(&HCSR04_TIM, &ic, HCSR04_TIM_CHANNEL);

    HAL_TIM_Base_Start(&HCSR04_TIM);
    HAL_TIM_IC_Start_IT(&HCSR04_TIM, HCSR04_TIM_CHANNEL);
}

float HCSR04_ReadCm(void)
{
    /* Reset state */
    echoReceived  = 0;
    waitingRising = 1;

    /* Set input capture to rising edge */
    __HAL_TIM_SET_CAPTUREPOLARITY(&HCSR04_TIM, HCSR04_TIM_CHANNEL,
                                   TIM_INPUTCHANNELPOLARITY_RISING);

    /* Send 10 µs trigger pulse */
    TRIG_Low();
    DelayUs(2);
    TRIG_High();
    DelayUs(10);
    TRIG_Low();

    /* Wait for echo with timeout */
    uint32_t startWait = HAL_GetTick();
    while (!echoReceived) {
        if ((HAL_GetTick() - startWait) > 50U) /* 50 ms safety timeout */
            return -1.0f;
    }

    /* Calculate pulse width in microseconds (handles counter wrap-around) */
    uint32_t pulseUs;
    if (captureFalling >= captureRising)
        pulseUs = captureFalling - captureRising;
    else
        pulseUs = (0xFFFFFFFFU - captureRising) + captureFalling + 1U;

    if (pulseUs >= ECHO_TIMEOUT_US)
        return -1.0f;  /* Out of range */

    return (float)pulseUs * SOUND_CM_PER_US;
}

/**
 * @brief  Timer input-capture interrupt callback.
 *         Called by HAL_TIM_IC_CaptureCallback in stm32f4xx_it.c.
 *         Make sure to call this from there:
 *           void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim) {
 *               HCSR04_CaptureCallback(htim);
 *           }
 */
void HCSR04_CaptureCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance != HCSR04_TIM.Instance) return;
    if (htim->Channel  != HAL_TIM_ACTIVE_CHANNEL_1) return;

    if (waitingRising) {
        /* Captured rising edge → record time, switch to falling */
        captureRising = HAL_TIM_ReadCapturedValue(htim, HCSR04_TIM_CHANNEL);
        waitingRising = 0;
        __HAL_TIM_SET_CAPTUREPOLARITY(htim, HCSR04_TIM_CHANNEL,
                                       TIM_INPUTCHANNELPOLARITY_FALLING);
    } else {
        /* Captured falling edge → record time, signal completion */
        captureFalling = HAL_TIM_ReadCapturedValue(htim, HCSR04_TIM_CHANNEL);
        echoReceived   = 1;
        /* Reset polarity for next measurement */
        __HAL_TIM_SET_CAPTUREPOLARITY(htim, HCSR04_TIM_CHANNEL,
                                       TIM_INPUTCHANNELPOLARITY_RISING);
    }
}
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    HCSR04_CaptureCallback(htim);
}
