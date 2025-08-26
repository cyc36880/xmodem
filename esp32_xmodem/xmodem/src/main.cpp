#include <Arduino.h>
#include <math.h>

/**
 * 下面为xmodem协议的实现
 * 只需要对接 xmodem_t 接口，以及调用 xmodem_send 即可，注意xmodem_send的返回值
 * 如果返回 XM_TIMEOUT_WAIT_START（等待起始） 可以重试几次 xmodem_send，如果是其他错误码，则表示传输失败，就不必重试了
 * 👍 重试时记得加个小延时！！！
 */

#define min(a, b) ((a) < (b) ? (a) : (b))

#define XMODEM_SOH 0x01
#define XMODEM_EOT 0x04
#define XMODEM_ACK 0x06
#define XMODEM_NAK 0x15
#define XMODEM_CAN 0x18
#define XMODEM_EOF 0x1A

#define PACKET_SIZE 128
#define MAX_RETRY 10

enum
{
    XM_OK = 0,
    XM_TIMEOUT_WAIT_START = -1,
    XM_RETRY_EXCEEDED = -2,
    XM_NO_ACK_AFTER_EOT = -3,
};

typedef void (*send_func_t)(const uint8_t *, size_t);
typedef int (*recv_func_t)(uint8_t *, size_t, uint32_t);

typedef struct
{
    send_func_t send_func;
    recv_func_t recv_func;
} xmodem_t;

static uint8_t calc_checksum(const uint8_t *data, size_t len)
{
    uint8_t sum = 0;
    while (len--)
        sum += *data++;
    return sum;
}

static bool wait_byte(xmodem_t *xmodem, uint8_t expected, uint32_t timeout_ms)
{
    uint8_t rev_b;
    if (xmodem->recv_func(&rev_b, 1, timeout_ms) <= 0)
    {
        return false;
    }
    if (rev_b != expected)
    {
        return false;
    }
    return true;
}

static bool send_packet(xmodem_t *xmodem, uint8_t block_no, const uint8_t *data)
{
    uint8_t frame[133];
    frame[0] = XMODEM_SOH;
    frame[1] = block_no;
    frame[2] = 255 - block_no;
    memcpy(&frame[3], data, PACKET_SIZE);
    frame[131] = calc_checksum(data, PACKET_SIZE);
    xmodem->send_func(frame, 132);
    return wait_byte(xmodem, XMODEM_ACK, 1000);
}

int xmodem_send(xmodem_t *xmodem, const uint8_t *data, size_t size, uint32_t timeout_ms)
{
    size_t offset = 0;
    uint8_t block_no = 1;
    uint8_t buffer[PACKET_SIZE];

    // 等待接收方发送 XMODEM_NAK
    if (!wait_byte(xmodem, XMODEM_NAK, timeout_ms))
    {
        return XM_TIMEOUT_WAIT_START;
    }

    while (offset < size)
    {
        size_t chunk = min(PACKET_SIZE, size - offset);
        memcpy(buffer, data + offset, chunk);
        if (chunk < PACKET_SIZE)
        {
            memset(buffer + chunk, XMODEM_EOF, PACKET_SIZE - chunk);
        }

        bool sent_ok = false;
        for (int retry = 0; retry < MAX_RETRY; retry++)
        {
            if (send_packet(xmodem, block_no, buffer))
            {
                sent_ok = true;
                break;
            }
        }

        if (!sent_ok)
        {
            uint8_t can = XMODEM_CAN;
            xmodem->send_func(&can, 1);
            return XM_RETRY_EXCEEDED;
        }

        offset += chunk;
        block_no++;
    }
    delay(300);
    uint8_t eot = XMODEM_EOT;
    xmodem->send_func(&eot, 1);
    if (!wait_byte(xmodem, XMODEM_ACK, timeout_ms))
    {
        return XM_NO_ACK_AFTER_EOT;
    }

    return XM_OK;
}

/**************************
 ******** 对接函数 ********
 ************************/

static void send_func(const uint8_t *buffer, size_t size)
{
    Serial2.write(buffer, size);
    Serial2.flush();
}

static int recv_func(uint8_t *buffer, size_t size, uint32_t timeout_ms)
{
    uint16_t rev_count = 0;
    uint32_t start_time = millis();
    while (millis() - start_time < timeout_ms)
    {
        while (Serial2.available())
        {
            *buffer = Serial2.read();
            buffer++;
            rev_count++;
            size--;
            if (size == 0)
            {
                goto exit;
            }
        }
    }
exit:
    return rev_count;
}

/**
 * 句柄 / 测试
 */
xmodem_t xmodem = {send_func, recv_func};

void setup()
{
    Serial.begin(115200);
    Serial2.begin(115200, SERIAL_8N1, RX2, TX2);
}

void loop()
{
    static const uint8_t dummy_bin[1024] = {// 示例数据
        0x07,0x07,0x07,0x07, 
        0x07,0x08,0x08,0x08,
        0x08,0x08,0x06,0x07,
    };
    int result = xmodem_send(&xmodem, dummy_bin, sizeof(dummy_bin), 1000);
    if (result == 0)
    {
        Serial.println("XMODEM 传输成功！");
    }
    else
    {
        Serial.printf("XMODEM 失败，错误码: %d\n", result);
    }
    delay(1000);
}
