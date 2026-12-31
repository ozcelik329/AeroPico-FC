ROOT ?= ../..
SRC = $(ROOT)/src
DEPS = $(ROOT)/.pio/libdeps/pico
SBUS = $(DEPS)/Bolder Flight Systems SBUS/src
CXXFLAGS = -std=gnu++17 -O2 -g0 -fno-fast-math -Wno-address-of-packed-member -MMD -MP -DARDUINO=10819 -D__FREERTOS -DMAVLINK_PARAMS_ENABLED -I. -I$(SRC) -I$(DEPS)/c_library_v2 -I"$(SBUS)" $(EXTRA)
SOURCES := $(shell find $(SRC) -name '*.cpp'|sort|grep -Ev '/(main|native_link_main|BlackboxSdSink|RP2350_SPI)\.cpp$$')
OBJ := $(patsubst $(SRC)/%.cpp,build/%.o,$(SOURCES)) build/sbus.o build/run.o
all: run
run: $(OBJ)
	$(CXX) $(EXTRA) -o $@ $^
build/%.o: $(SRC)/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(CXXFLAGS) -c "$<" -o $@
build/sbus.o:
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c "$(SBUS)/sbus.cpp" -o $@
RUNNER ?= run.cpp
build/run.o: $(RUNNER)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@
clean:
	rm -rf build run
-include $(OBJ:.o=.d)
