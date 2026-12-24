GAME_TITLE := X5 DSi Probe
GAME_SUBTITLE1 := Native probe
GAME_SUBTITLE2 := test
TARGET := x5probe
BUILD := build
SOURCES := source
INCLUDES := include build
ARCH := -march=armv5te -mtune=arm946e-s -mthumb
CFLAGS := -g -Wall -O2 -ffunction-sections -fdata-sections   -DARM9
ASFLAGS := -g 
LDFLAGS = -specs=ds_arm9.specs -g  -Wl,-Map,
LIBS := -lmm9 -lfat -lnds9
LIBDIRS := 
ifneq (,)
export OUTPUT := /
export NITRO_FILES := /nitro
export VPATH := 
export DEPSDIR := /
CFILES := 
export OFILES := 
export INCLUDE :=   -I/
export LIBPATHS := 
export LD := 
export CC := 
.PHONY:  clean
:
	@[ -d  ] || mkdir -p 
	@ --no-print-directory -C  -f /Makefile
clean:
	@rm -fr  .elf .nds
else
DEPENDS := 
.nds : .elf
.elf : 
-include 
endif
