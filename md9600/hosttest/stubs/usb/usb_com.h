// Host-test stand-in for usb/usb_com.h: the buffers and flags the CPS code
// shares with usbd_cdc_if.c, and the way out to the PC. test_aprs.c defines them.
#ifndef HOSTTEST_USB_COM_H
#define HOSTTEST_USB_COM_H
#include "main.h"
#include "usbd_cdc.h"

#define COM_BUFFER_SIZE        2048
#define COM_REQUESTBUFFER_SIZE COM_BUFFER_SIZE

extern volatile int comRecvMMDVMIndexIn;
extern volatile int comRecvMMDVMIndexOut;
extern volatile int comRecvMMDVMFrameCount;
extern volatile int com_request;
extern volatile uint8_t com_requestbuffer[COM_REQUESTBUFFER_SIZE];
extern volatile uint8_t usbComSendBuf[COM_BUFFER_SIZE];

// From usbd_cdc_if.h, which the real usb_com.h includes
extern USBD_CDC_ItfTypeDef USBD_Interface_fops_FS;
uint8_t CDC_Transmit_FS(uint8_t *Buf, uint16_t Len);
#endif
