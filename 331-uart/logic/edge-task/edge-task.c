#include "edge-task/edge-task.h"
#include "systime/systime.h"
#include <stddef.h>

#define EMPTY_V 0.05f
#define RISE_V 2.0f
#define FULL_V 3.2f
#define FALL_V 1.3f
#define TIMEOUT_US 2000000

typedef enum {
    EDGE_STATE_IDLE,
    EDGE_STATE_DISCHARGE,
    EDGE_STATE_RISE,
    EDGE_STATE_CHARGE,
    EDGE_STATE_FALL,
} edge_state_t;

static edge_state_t edge_state;
static platform_line_mode_t edge_mode;
static edge_task_callback_t edge_callback;
static uint64_t phase_start_us;
static uint32_t rise_time_us;

static void enter(edge_state_t next_state, bool line_high)
{
    platform_line_set(edge_mode, line_high);
    phase_start_us = systime_us();
    edge_state = next_state;
}

static void finish(bool ok, uint32_t fall_us)
{
    edge_state = EDGE_STATE_IDLE;
    edge_task_callback_t callback = edge_callback;
    edge_callback = NULL;
    if (callback != NULL)
    {
        callback(edge_mode, ok, rise_time_us, fall_us);
    }
}

bool edge_task_start(platform_line_mode_t mode, edge_task_callback_t on_done)
{
    if (edge_state != EDGE_STATE_IDLE)
    {
        return false;
    }

    edge_mode = mode;
    edge_callback = on_done;
    rise_time_us = 0;
    enter(EDGE_STATE_DISCHARGE, false);
    return true;
}

void edge_task_handle(void)
{
    if (edge_state == EDGE_STATE_IDLE)
    {
        return;
    }

    uint64_t elapsed_us = systime_us() - phase_start_us;
    if (elapsed_us > TIMEOUT_US)
    {
        finish(false, 0);
        return;
    }

    float v = platform_voltage_read();

    switch (edge_state)
    {
    case EDGE_STATE_DISCHARGE:
        if (v < EMPTY_V)
        {
            enter(EDGE_STATE_RISE, true);
        }
        break;

    case EDGE_STATE_RISE:
        if (v > RISE_V)
        {
            rise_time_us = (uint32_t)elapsed_us;
            enter(EDGE_STATE_CHARGE, true);
        }
        break;

    case EDGE_STATE_CHARGE:
        if (v > FULL_V)
        {
            enter(EDGE_STATE_FALL, false);
        }
        break;

    case EDGE_STATE_FALL:
        if (v < FALL_V)
        {
            finish(true, (uint32_t)elapsed_us);
        }
        break;

    case EDGE_STATE_IDLE:
        break;
    }
}
