// Host-test stand-in for the ST USB device stack, as far as usbd_cdc_if.c reaches
// for it. The real usbd_cdc_if.h includes this. test_aprs.c plays the stack: it
// hands USB packets from the "PC" to the interface's Receive function and
// collects what CDC_Transmit_FS() sends.
#ifndef HOSTTEST_USBD_CDC_H
#define HOSTTEST_USBD_CDC_H
#include "main.h"

typedef enum { USBD_OK = 0, USBD_BUSY, USBD_EMEM, USBD_FAIL } USBD_StatusTypeDef;

#define CDC_SEND_ENCAPSULATED_COMMAND 0x00U
#define CDC_GET_ENCAPSULATED_RESPONSE 0x01U
#define CDC_SET_COMM_FEATURE          0x02U
#define CDC_GET_COMM_FEATURE          0x03U
#define CDC_CLEAR_COMM_FEATURE        0x04U
#define CDC_SET_LINE_CODING           0x20U
#define CDC_GET_LINE_CODING           0x21U
#define CDC_SET_CONTROL_LINE_STATE    0x22U
#define CDC_SEND_BREAK                0x23U
#define CDC_OUT_EP                    0x01U

#ifndef UNUSED
#define UNUSED(X) (void)(X)
#endif
#define SAFE_MIN(a, b) ((a) < (b) ? (a) : (b))

typedef struct { uint32_t maxpacket; } USBD_EndpointTypeDef;
typedef struct { USBD_EndpointTypeDef ep_out[16]; void *pClassData; } USBD_HandleTypeDef;
typedef struct { uint8_t *TxBuffer; uint32_t TxLength; volatile uint32_t TxState; } USBD_CDC_HandleTypeDef;
typedef struct
{
	int8_t (*Init)(void);
	int8_t (*DeInit)(void);
	int8_t (*Control)(uint8_t cmd, uint8_t *pbuf, uint16_t length);
	int8_t (*Receive)(uint8_t *Buf, uint32_t *Len);
	int8_t (*TransmitCplt)(uint8_t *Buf, uint32_t *Len, uint8_t epnum);
} USBD_CDC_ItfTypeDef;

uint8_t USBD_CDC_SetTxBuffer(USBD_HandleTypeDef *pdev, uint8_t *pbuff, uint32_t length);
uint8_t USBD_CDC_SetRxBuffer(USBD_HandleTypeDef *pdev, uint8_t *pbuff);
uint8_t USBD_CDC_ReceivePacket(USBD_HandleTypeDef *pdev);
uint8_t USBD_CDC_TransmitPacket(USBD_HandleTypeDef *pdev);
uint8_t USBD_LL_FlushEP(USBD_HandleTypeDef *pdev, uint8_t ep_addr);
#endif
