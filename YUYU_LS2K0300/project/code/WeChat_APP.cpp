#include "WeChat_APP.h" 

zf_driver_udp udp_server; // UDP服务驱动
// UDP
uint32_t read_len = 0; // 接收数据长度
uint8_t recv_buff[UDP_RECV_BUF_SIZE]; // 接收缓冲区

/*
 * @brief 初始化UDP连接
 * @return int8_t 0:成功 -1:失败
 * @author yuyu
*/
int8_t UDP_connect_init(void)
{
    // 注意：这里IP地址设为0.0.0.0，表示接收来自任何IP的连接
    if(udp_server.init("0.0.0.0", UDP_PORT) == 0)
    {
        printf("UDP server initialized successfully on port %d\r\n", UDP_PORT);
        return 0;
    }
    else
    {
        printf("Failed to initialize UDP server\r\n");
        return -1;
    }
}

/*
 * @brief 等待小程序连接
 * @return bool true:成功 false:失败
 * @author yuyu
*/
bool wait_for_app_connection(void) 
{ 
    printf("Waiting for app connection...\r\n"); 
    // 等待小程序发送连接请求
    while(1) 
    { 
        read_len = udp_server.read_data(recv_buff, sizeof(recv_buff)); // 接收数据
        if(read_len > 0) // 接收成功
        { 
            // 打印接收到的数据长度和内容
            printf("Received data length: %d\r\n", read_len);
            printf("Received data: %.*s\r\n", (int)read_len, recv_buff);
            // 检查是否是连接请求 
            if(strncmp((char*)recv_buff, "CONNECT", 7) == 0) 
            { 
                printf("App connected successfully!\r\n"); 
                // 发送连接成功响应 
                const char* connect_response = "{\"status\":\"connected\"}"; 
                udp_server.send_data((uint8*)connect_response, strlen(connect_response)); 
                printf("Sent response: %s\r\n", connect_response);
                return true; 
            } 
            else 
            {
                printf("Unknown command received\r\n");
            }
        } 
        system_delay_ms(100); 
    } 
}

/*
 * @brief 处理UDP连接请求
 * @return void
 * @author yuyu
*/
void UDP_connect(void)
{
    read_len = udp_server.read_data(recv_buff, sizeof(recv_buff)); // 读取UDP数据
    if(read_len > 0) // 如果有数据可读
    {
        printf("Received: %.*s\r\n", (int)read_len, recv_buff);
        
        if(strncmp((char*)recv_buff, "CONNECT", 7) == 0)
        {
            const char* resp = "{\"status\":\"connected\"}";
            udp_server.send_data((uint8*)resp, strlen(resp));
        }
        else if(strncmp((char*)recv_buff, "SET_SPEED", 9) == 0)
        {
            int16_t speed = set_speed;
            char json[128];
            snprintf(json, sizeof(json), "{\"speed\":%d}", speed);
            udp_server.send_data((uint8*)json, strlen(json));
        }
        else // 其他未知命令
        {
            const char* err = "{\"error\":\"Unknown cmd\"}";
            udp_server.send_data((uint8*)err, strlen(err));
        }
    }
}
