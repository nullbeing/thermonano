CROSS ?= aarch64-linux-gnu-
CC = $(CROSS)gcc
CXX = $(CROSS)g++
SYSROOT ?= /tmp/trixie-root
LIBCAMERA_CFLAGS ?= -I$(SYSROOT)/usr/include/libcamera
LIBCAMERA_LIBS ?= $(SYSROOT)/usr/lib/aarch64-linux-gnu/libstdc++.so.6 \
                  -L$(SYSROOT)/usr/lib/aarch64-linux-gnu \
                  -Wl,--no-as-needed -lcamera -lcamera-base \
                  -Wl,--sysroot=$(SYSROOT)
CFLAGS ?= -O2 -Wall -Wextra
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wno-unused-parameter -Isrc -Ivendor/mlx90640 -I/usr/include/freetype2
LDFLAGS ?=
LDLIBS ?= -lfreetype -lpthread -lm $(LIBCAMERA_LIBS)

TARGET = build/thermonano
SRCS = src/main.cpp src/canvas.cpp src/ttf_text.cpp src/thermal.cpp \
       src/enhance.cpp src/ui.cpp src/screenshot.cpp src/visible_camera.cpp \
       src/mlx90640_i2c.cpp
OBJS = $(SRCS:src/%.cpp=build/%.o)
VENDOR_C = vendor/mlx90640/MLX90640_API.c
VENDOR_OBJ = build/MLX90640_API.o

.PHONY: all clean applaunch

all: $(TARGET)

$(TARGET): $(OBJS) $(VENDOR_OBJ)
	@mkdir -p build
	$(CXX) $(LDFLAGS) -o $@ $(OBJS) $(VENDOR_OBJ) $(LDLIBS)

build/%.o: src/%.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/visible_camera.o: src/visible_camera.cpp
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(LIBCAMERA_CFLAGS) -std=c++20 -c $< -o $@

$(VENDOR_OBJ): $(VENDOR_C)
	@mkdir -p build
	$(CC) $(CFLAGS) -Ivendor/mlx90640 -c $< -o $@

clean:
	rm -rf build

applaunch: $(TARGET) assets/icon/thermonano-96.png
	rm -rf dist/APPLaunch
	mkdir -p dist/APPLaunch/applications dist/APPLaunch/bin \
	         dist/APPLaunch/share/images dist/APPLaunch/share/thermonano/fonts
	install -m 755 $(TARGET) dist/APPLaunch/bin/thermonano
	install -m 644 packaging/thermonano.desktop dist/APPLaunch/applications/thermonano.desktop
	install -m 644 assets/icon/thermonano-96.png dist/APPLaunch/share/images/thermonano.png
	install -m 644 assets/fonts/IBMPlexMono-Medium.ttf dist/APPLaunch/share/thermonano/fonts/
	install -m 644 assets/fonts/IBMPlexMono-SemiBold.ttf dist/APPLaunch/share/thermonano/fonts/
	install -m 644 assets/fonts/IBMPlexMono-Bold.ttf dist/APPLaunch/share/thermonano/fonts/
	install -m 644 assets/fonts/IBM-Plex-LICENSE.txt dist/APPLaunch/share/thermonano/fonts/
	install -m 644 vendor/mlx90640/LICENSE.txt dist/APPLaunch/share/thermonano/fonts/MLX90640-API-LICENSE.txt
