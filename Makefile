RACK_DIR ?= ../Rack-SDK
SOURCES += $(wildcard src/*.cpp)
DISTRIBUTABLES += res LICENSE patches
include $(RACK_DIR)/plugin.mk
