#ifndef _WECHAT_APP_H_
#define _WECHAT_APP_H_

#include "zf_common_headfile.hpp"

/****************************** UDP ******************************/
#define USE_WECHAT_APP      (0)
#define UDP_RECV_BUF_SIZE   (1024)
#define UDP_PORT            (8080)

extern uint32_t read_len;
extern uint8_t recv_buff[UDP_RECV_BUF_SIZE];

int8_t UDP_connect_init(void);
bool wait_for_app_connection(void);
void UDP_connect(void);

#endif
 