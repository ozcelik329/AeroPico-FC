#pragma once
#include <stdint.h>

// Pico SDK defines uint explicitly. Do not depend on the host libc.
using uint = unsigned int;

constexpr uint32_t I2C_IC_RAW_INTR_STAT_TX_ABRT_BITS = 0x40;
constexpr uint32_t I2C_IC_RAW_INTR_STAT_RX_OVER_BITS = 0x02;
constexpr uint32_t I2C_IC_RAW_INTR_STAT_RX_UNDER_BITS = 0x01;
constexpr uint32_t I2C_IC_RAW_INTR_STAT_TX_OVER_BITS = 0x08;
constexpr uint32_t I2C_IC_RAW_INTR_STAT_STOP_DET_BITS = 0x200;
constexpr uint32_t I2C_IC_STATUS_MST_ACTIVITY_BITS = 0x20;
struct i2c_hw_t {
    uint32_t raw_intr_stat=0, status=0, rxflr=0, txflr=0, clr_intr=0;
    uint32_t data_cmd=0,enable=0,tar=0,dma_cr=0;
};
struct i2c_inst_t { i2c_hw_t* hw; bool restart_on_next = false; };
constexpr i2c_inst_t *i2c0 = nullptr;
constexpr uint i2c_get_dreq(i2c_inst_t*,bool) {return 0;}
#define I2C_IC_DATA_CMD_CMD_BITS 256
#define I2C_IC_DATA_CMD_STOP_BITS 512
#define I2C_IC_DATA_CMD_RESTART_BITS 1024
