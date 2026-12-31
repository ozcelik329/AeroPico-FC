#pragma once
struct i2c_hw_t { uint32_t data_cmd,enable,tar; };
struct i2c_inst_t {i2c_hw_t* hw;};
constexpr i2c_inst_t *i2c0 = nullptr;
constexpr uint i2c_get_dreq(i2c_inst_t*,bool) {return 0;}
#define I2C_IC_DATA_CMD_CMD_BITS 256
#define I2C_IC_DATA_CMD_STOP_BITS 512
#define I2C_IC_DATA_CMD_RESTART_BITS 1024
