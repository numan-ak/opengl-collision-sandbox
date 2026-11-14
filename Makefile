# Bilgisayar Grafiği Ödev I - Numan AK (B221210105)
#
#   make          -> derle
#   make run      -> derle ve çalıştır
#   make selftest -> analitik testleri GJK ile karşılaştır
#   make clean    -> temizle
#
# Linux (apt), macOS (Homebrew) ve Windows (MSYS2 MINGW64 kabuğu) otomatik algılanır.

CXX      ?= g++
CC       ?= gcc
CXXFLAGS ?= -std=c++17 -O2 -Wall
CFLAGS   ?= -O2
TARGET   := collision_demo

UNAME_S ?= $(shell uname -s)

ifeq ($(UNAME_S),Darwin)
    BREW   := $(shell brew --prefix)
    INC    += -I$(BREW)/include -DGL_SILENCE_DEPRECATION
    LIBS   += -L$(BREW)/lib -lglfw -lGLEW -framework OpenGL
else ifneq (,$(findstring MINGW,$(UNAME_S)))
    TARGET := collision_demo.exe
    # libgcc, libstdc++ ve winpthread statik bağlanır: .exe yanında yalnızca
    # glew32.dll ve glfw3.dll yeterli olur (Gezgin'den çift tıklayınca da açılır)
    LIBS   += -lglfw3 -lglew32 -lopengl32 -lgdi32 -static-libgcc -static-libstdc++ \
              -Wl,-Bstatic,--whole-archive -lwinpthread -Wl,--no-whole-archive,-Bdynamic
else ifneq (,$(findstring MSYS,$(UNAME_S)))
    $(error MSYS kabuğu yerine "MSYS2 MINGW64" kabuğunu açın)
else
    LIBS   += -lglfw -lGLEW -lGL -lm
endif

OBJS := build/main.o build/ufbx.o

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) -o $@ $^ $(LDFLAGS) $(LIBS)

build/main.o: src/main.cpp src/ufbx.h src/stb_easy_font.h src/stb_truetype.h | build
	$(CXX) $(CXXFLAGS) $(INC) -c $< -o $@

build/ufbx.o: src/ufbx.c src/ufbx.h | build
	$(CC) $(CFLAGS) -c $< -o $@

build:
	mkdir -p build

run: $(TARGET)
	./$(TARGET)

selftest: $(TARGET)
	./$(TARGET) --selftest 100000

clean:
	rm -rf build collision_demo collision_demo.exe

.PHONY: all run selftest clean
