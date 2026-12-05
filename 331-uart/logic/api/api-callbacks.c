#include "api-commands.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include "firmware.h"
#include "device/device.h"
#include "profiling/profiling.h"
#include "systime/systime.h"
#include "led-task/led-task.h"
#include "button-task/button-task.h"
#include "pi-task/pi-task.h"
#include "edge-task/edge-task.h"
#include "uart-task/uart-task.h"
#include "block-task/block-task.h"

static bool parse_u32(const char *text, uint32_t *value)
{
    if (!isdigit((unsigned char)text[0]))
    {
        return false;
    }

    char *end;
    errno = 0;
    unsigned long number = strtoul(text, &end, 10);

    if (*end != '\0' || errno == ERANGE || number > UINT32_MAX)
    {
        return false;
    }

    *value = (uint32_t)number;
    return true;
}

static bool parse_i32(const char *text, int32_t *value)
{
    const char *p = text;
    if (*p == '-' || *p == '+')
    {
        p++;
    }
    if (!isdigit((unsigned char)*p))
    {
        return false;
    }

    char *end;
    errno = 0;
    long number = strtol(text, &end, 10);

    if (*end != '\0' || errno == ERANGE || number < INT32_MIN || number > INT32_MAX)
    {
        return false;
    }

    *value = (int32_t)number;
    return true;
}

static void cmd_info(const command_t *command)
{
    (void)command;
    device_info_t info;
    device_get_info(&info);

    printf("name: %s\n", FIRMWARE_NAME);
    printf("version: %s\n", FIRMWARE_VERSION);
    printf("project: %s\n", FIRMWARE_PROJECT);
    printf("repo: %s\n", FIRMWARE_REPO);
    printf("board: %s\n", info.board);
    printf("serial: %s\n", info.serial);
    printf("chip: manufacturer 0x%03x, part 0x%04x, revision %u\n",
           (unsigned)info.manufacturer, (unsigned)info.part, (unsigned)info.revision);
    printf("pico-sdk: %s\n", info.sdk_version);
}

static void cmd_uptime(const command_t *command)
{
    (void)command;
    printf("uptime: %llu ms\n", systime_ms());
}

static void print_led_state(void)
{
    const char *state_str = "unknown";
    switch (led_task_get_state())
    {
    case LED_STATE_OFF:
        state_str = "off";
        break;
    case LED_STATE_ON:
        state_str = "on";
        break;
    case LED_STATE_BLINK:
        state_str = "blink";
        break;
    }

    printf("led: %s, period %u ms\n", state_str, (unsigned)led_task_get_period_ms());
}

static void cmd_led_enable(const command_t *command)
{
    (void)command;
    led_task_set_state(LED_STATE_ON);
    print_led_state();
}

static void cmd_led_disable(const command_t *command)
{
    (void)command;
    led_task_set_state(LED_STATE_OFF);
    print_led_state();
}

static void cmd_led_blink(const command_t *command)
{
    (void)command;
    led_task_set_state(LED_STATE_BLINK);
    print_led_state();
}

static void cmd_led_period(const command_t *command)
{
    uint32_t period_ms;

    if (command->argc != 1 || !parse_u32(command->argv[0], &period_ms))
    {
        printf("error: usage led_period <period_ms>\n");
        return;
    }

    if (!led_task_set_period_ms(period_ms))
    {
        printf("error: period_ms must be greater than 0\n");
        return;
    }

    print_led_state();
}

static void cmd_button(const command_t *command)
{
    (void)command;
    const char *state_str = button_task_is_pressed() ? "pressed" : "released";
    printf("button: %s, presses %u\n", state_str, (unsigned)button_task_get_press_count());
}

static void cmd_pi_start(const command_t *command)
{
    uint32_t terms = 1000000;

    if (command->argc > 1)
    {
        printf("error: usage pi_start [<terms>]\n");
        return;
    }

    if (command->argc == 1)
    {
        if (!parse_u32(command->argv[0], &terms))
        {
            printf("error: usage pi_start [<terms>]\n");
            return;
        }

        if (terms == 0)
        {
            printf("error: terms must be greater than 0\n");
            return;
        }
    }

    if (!pi_task_start(terms))
    {
        printf("error: pi is busy\n");
        return;
    }

    printf("pi: started, %u terms\n", (unsigned)terms);
}

static void cmd_pi(const command_t *command)
{
    (void)command;
    pi_state_t state = pi_task_get_state();

    switch (state)
    {
    case PI_STATE_NOT_STARTED:
        printf("pi: not started\n");
        break;

    case PI_STATE_RUNNING:
        printf("pi: running\n");
        break;

    case PI_STATE_READY:
    {
        double result;
        uint64_t time_ms;
        if (pi_task_get_result(&result, &time_ms))
        {
            printf("pi: %.9f in %llu ms\n", result, time_ms);
        }
        break;
    }
    }
}

static void cmd_profiling(const command_t *command)
{
    (void)command;
#if PROFILING_ENABLED
    profiling_result_t result;
    for (uint32_t id = 0; id < PROFILING_MAX_STOPWATCHES; id++)
    {
        if (profiling_get(id, &result))
        {
            printf("%-10s count %-10u mean %.2f us  max %u us\n",
                   result.name, (unsigned)result.count, result.mean_us, (unsigned)result.max_us);
        }
    }
#else
    printf("profiling is disabled in this build\n");
#endif
}

static void cmd_profiling_reset(const command_t *command)
{
    (void)command;
    profiling_reset();
    printf("profiling reset\n");
}

static void print_edge(platform_line_mode_t mode, bool ok, uint32_t rise_us, uint32_t fall_us)
{
    const char *mode_str = (mode == PLATFORM_LINE_PUSH_PULL) ? "pp" : "od";
    if (!ok)
    {
        printf("edge %s: timeout\n", mode_str);
        return;
    }

    printf("edge %s: rise %.1f ms, fall %.1f ms\n", mode_str, rise_us / 1000.0f, fall_us / 1000.0f);
}

static void cmd_edge(const command_t *command)
{
    platform_line_mode_t mode;

    if (command->argc != 1)
    {
        printf("error: usage edge pp|od\n");
        return;
    }

    if (strcmp(command->argv[0], "pp") == 0)
    {
        mode = PLATFORM_LINE_PUSH_PULL;
    }
    else if (strcmp(command->argv[0], "od") == 0)
    {
        mode = PLATFORM_LINE_OPEN_DRAIN;
    }
    else
    {
        printf("error: usage edge pp|od\n");
        return;
    }

    if (!edge_task_start(mode, print_edge))
    {
        printf("error: edge is busy\n");
    }
}

#define ECHO_MAX_LEN 32

static void print_bytes(const uint8_t *data, size_t size)
{
    for (size_t i = 0; i < size; i++)
    {
        putchar(isprint(data[i]) ? data[i] : '.');
    }
}

static void print_errors(uint32_t errors)
{
    printf("err:");
    if (errors == 0)
    {
        printf(" none");
        return;
    }
    if (errors & PLATFORM_UART_FE)
    {
        printf(" FE");
    }
    if (errors & PLATFORM_UART_PE)
    {
        printf(" PE");
    }
    if (errors & PLATFORM_UART_BE)
    {
        printf(" BE");
    }
    if (errors & PLATFORM_UART_OE)
    {
        printf(" OE");
    }
}

static void cmd_loop(const command_t *command)
{
    if (command->argc != 1)
    {
        printf("error: usage loop internal|pins\n");
        return;
    }

    if (strcmp(command->argv[0], "internal") == 0)
    {
        platform_uart_loop_set(true);
        printf("loop: internal\n");
    }
    else if (strcmp(command->argv[0], "pins") == 0)
    {
        platform_uart_loop_set(false);
        printf("loop: pins\n");
    }
    else
    {
        printf("error: usage loop internal|pins\n");
    }
}

static void print_echo(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("rx: ");
    print_bytes(data, size);
    printf(" ");
    print_errors(errors);
    printf("\n");
}

static bool check_uart_text_arg(const command_t *command, const char *usage, const char **text, size_t *len)
{
    if (command->argc != 1)
    {
        printf("error: usage %s\n", usage);
        return false;
    }

    size_t n = strlen(command->argv[0]);
    if (n > ECHO_MAX_LEN)
    {
        printf("error: text longer than 32\n");
        return false;
    }

    *text = command->argv[0];
    *len = n;
    return true;
}

static void cmd_echo(const command_t *command)
{
    const char *text;
    size_t len;
    if (!check_uart_text_arg(command, "echo <text>", &text, &len))
    {
        return;
    }

    if (!uart_task_start(PLATFORM_UART0, PLATFORM_UART0, (const uint8_t *)text, len, print_echo))
    {
        printf("error: uart is busy\n");
    }
}

static const char text_line[] = "0123456789ABCDEFGHIJKLMNOPQRSTUV";

static void print_link_back(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("1->0: ");
    print_bytes(data, size);
    printf(" ");
    print_errors(errors);
    printf("\n");
}

static void print_link_forth(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("0->1: ");
    print_bytes(data, size);
    printf(" ");
    print_errors(errors);
    printf("\n");

    if (!uart_task_start(PLATFORM_UART1, PLATFORM_UART0, data, size, print_link_back))
    {
        printf("error: uart is busy\n");
    }
}

static void cmd_link(const command_t *command)
{
    const char *text;
    size_t len;
    if (!check_uart_text_arg(command, "link <text>", &text, &len))
    {
        return;
    }

    if (!uart_task_start(PLATFORM_UART0, PLATFORM_UART1, (const uint8_t *)text, len, print_link_forth))
    {
        printf("error: uart is busy\n");
    }
}

static void cmd_baud_shift(const command_t *command)
{
    int32_t percent;
    if (command->argc != 1 || !parse_i32(command->argv[0], &percent))
    {
        printf("error: usage baud_shift <percent>\n");
        return;
    }

    if (percent < -50 || percent > 50)
    {
        printf("error: percent must be -50..50\n");
        return;
    }

    uint32_t target = (uint32_t)(115200 * (100 + percent) / 100);
    uint32_t actual = platform_uart_baud_set(PLATFORM_UART1, target);
    printf("baud_shift: uart1 %u baud\n", (unsigned)actual);
}

static void print_text(const uint8_t *data, size_t size, uint32_t errors)
{
    printf("text: %u chars ", (unsigned)size);
    print_bytes(data, size);
    printf(" ");
    print_errors(errors);
    printf("\n");
}

static void cmd_text(const command_t *command)
{
    (void)command;
    if (!uart_task_start(PLATFORM_UART1, PLATFORM_UART0, (const uint8_t *)text_line, sizeof(text_line) - 1, print_text))
    {
        printf("error: uart is busy\n");
    }
}

static bool parse_parity(const char *text, platform_parity_t *parity)
{
    if (strcmp(text, "none") == 0)
    {
        *parity = PLATFORM_PARITY_NONE;
        return true;
    }
    if (strcmp(text, "even") == 0)
    {
        *parity = PLATFORM_PARITY_EVEN;
        return true;
    }
    if (strcmp(text, "odd") == 0)
    {
        *parity = PLATFORM_PARITY_ODD;
        return true;
    }
    return false;
}

static void cmd_parity(const command_t *command)
{
    platform_parity_t p0;
    platform_parity_t p1;

    if (command->argc != 2 || !parse_parity(command->argv[0], &p0) || !parse_parity(command->argv[1], &p1))
    {
        printf("error: usage parity none|even|odd none|even|odd\n");
        return;
    }

    platform_uart_parity_set(PLATFORM_UART0, p0);
    platform_uart_parity_set(PLATFORM_UART1, p1);
    printf("parity: uart0 %s, uart1 %s\n", command->argv[0], command->argv[1]);
}

#define BLOCK_SIZE 64

static uint8_t block_tx[BLOCK_SIZE];
static bool block_irq_mode;

static void print_block(const uint8_t *data, size_t size, uint32_t errors)
{
    platform_uart_rx_irq_set(false);
    bool match = (size > 0 && size <= BLOCK_SIZE && memcmp(data, block_tx, size) == 0);
    printf("block %s: %u/%d %s, ", block_irq_mode ? "irq" : "poll", (unsigned)size, BLOCK_SIZE, match ? "match" : "mismatch");
    print_errors(errors);
    printf("\n");
}

static void cmd_block(const command_t *command)
{
    if (command->argc != 1)
    {
        printf("error: usage block irq|poll\n");
        return;
    }

    if (strcmp(command->argv[0], "irq") == 0)
    {
        block_irq_mode = true;
    }
    else if (strcmp(command->argv[0], "poll") == 0)
    {
        block_irq_mode = false;
    }
    else
    {
        printf("error: usage block irq|poll\n");
        return;
    }

    for (size_t i = 0; i < BLOCK_SIZE; i++)
    {
        block_tx[i] = (uint8_t)i;
    }

    platform_uart_rx_irq_set(block_irq_mode);
    if (!uart_task_start(PLATFORM_UART1, PLATFORM_UART0, block_tx, BLOCK_SIZE, print_block))
    {
        platform_uart_rx_irq_set(false);
        printf("error: uart is busy\n");
    }
}

#define SCOPE_SAMPLES PLATFORM_BLOCK_MAX
#define SCOPE_BAUD_MIN 9600
#define SCOPE_BAUD_MAX 115200
#define SCOPE_TEXT_MAX 4

static uint32_t scope_baud;
static uint8_t scope_rx[SCOPE_TEXT_MAX];
static size_t scope_rx_size;
static uint32_t scope_rx_errors;
static bool scope_rx_done;

static void print_scope_rx(const uint8_t *data, size_t size, uint32_t errors)
{
    if (size > SCOPE_TEXT_MAX)
    {
        size = SCOPE_TEXT_MAX;
    }
    memcpy(scope_rx, data, size);
    scope_rx_size = size;
    scope_rx_errors = errors;
    scope_rx_done = true;
}

static void print_scope(const uint16_t *samples, uint32_t count, uint32_t time_us)
{
    (void)time_us;
    platform_uart_baud_set(PLATFORM_UART0, 115200);
    platform_uart_baud_set(PLATFORM_UART1, 115200);

    printf("scope: %u samples, %u Hz, %u baud, uart1 ",
           (unsigned)count, (unsigned)PLATFORM_SAMPLE_RATE_HZ, (unsigned)scope_baud);
    if (scope_rx_done)
    {
        print_bytes(scope_rx, scope_rx_size);
        printf(" ");
        print_errors(scope_rx_errors);
    }
    else
    {
        printf("pending");
    }
    printf("\n");

    for (uint32_t i = 0; i < count; i++)
    {
        printf("%u", (unsigned)samples[i]);
        if ((i + 1) % 16 == 0 || i + 1 == count)
        {
            printf("\n");
        }
        else
        {
            printf(" ");
        }
    }
    printf("scope: end\n");
}

static void cmd_scope(const command_t *command)
{
    uint32_t baud;
    if (command->argc != 2 || !parse_u32(command->argv[0], &baud) ||
        baud < SCOPE_BAUD_MIN || baud > SCOPE_BAUD_MAX)
    {
        printf("error: usage scope <baud> <text>\n");
        return;
    }

    size_t len = strlen(command->argv[1]);
    if (len == 0 || len > SCOPE_TEXT_MAX)
    {
        printf("error: usage scope <baud> <text>\n");
        return;
    }

    scope_baud = baud;
    scope_rx_size = 0;
    scope_rx_errors = 0;
    scope_rx_done = false;

    platform_uart_baud_set(PLATFORM_UART0, baud);
    platform_uart_baud_set(PLATFORM_UART1, baud);

    if (!block_task_start(SCOPE_SAMPLES, print_scope))
    {
        platform_uart_baud_set(PLATFORM_UART0, 115200);
        platform_uart_baud_set(PLATFORM_UART1, 115200);
        printf("error: adc busy\n");
        return;
    }

    if (!uart_task_start(PLATFORM_UART0, PLATFORM_UART1, (const uint8_t *)command->argv[1], len, print_scope_rx))
    {
        printf("error: uart is busy\n");
    }
}

const api_command_t api_commands[] = {
    { "info", "device passport", cmd_info },
    { "uptime", "time since reset", cmd_uptime },
    { "led_enable", "turn led on", cmd_led_enable },
    { "led_disable", "turn led off", cmd_led_disable },
    { "led_blink", "turn led blink", cmd_led_blink },
    { "led_period", "set blink period: led_period <period_ms>", cmd_led_period },
    { "button", "button state and press count", cmd_button },
    { "pi_start", "start pi calculation: pi_start [<terms>]", cmd_pi_start },
    { "pi", "pi calculation result or status", cmd_pi },
    { "profiling", "stopwatch profiling: profiling", cmd_profiling },
    { "profiling_reset", "reset profiling stopwatches", cmd_profiling_reset },
    { "edge", "rise and fall of the RC line: edge pp|od", cmd_edge },
    { "loop", "UART0 loopback: loop internal|pins", cmd_loop },
    { "echo", "text through UART0 and back: echo <text>", cmd_echo },
    { "link", "text from UART0 to UART1 and back: link <text>", cmd_link },
    { "baud_shift", "shift UART1 baud rate: baud_shift <percent>", cmd_baud_shift },
    { "text", "32 characters from UART1 to UART0", cmd_text },
    { "parity", "parity of UART0 and UART1: parity <rx> <tx>", cmd_parity },
    { "block", "64 bytes from UART1 to UART0: block irq|poll", cmd_block },
    { "scope", "UART0 line on ADC: scope <baud> <text>", cmd_scope }
};

const uint32_t api_command_count = sizeof(api_commands) / sizeof(api_commands[0]);
