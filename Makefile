RACK_DIR ?= ../Rack-SDK
include $(RACK_DIR)/arch.mk
SOURCES += $(wildcard src/*.cpp)
DISTRIBUTABLES += res LICENSE patches $(wildcard ethers)
ifdef ARCH_WIN
	LDFLAGS += -lws2_32
endif
include $(RACK_DIR)/plugin.mk
