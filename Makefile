# seagrass — minimal Pomodoro / late-night-reminder tray app.
# deps provided by the nix devShell (flake.nix): gcc, imgui, glfw, glew, gtk3,
# libappindicator-gtk3, pkg-config.
#
#   make          build
#   make run      run  (from the devShell)
#   make clean    remove build artifacts

CXX      ?= g++
CXXFLAGS = -std=c++17 -O2 -Wall -Wextra
LDFLAGS  =

IMGUI = third_party/imgui
TRAY  = third_party/tray

# imgui core + GLFW/OpenGL3 backend implementation
IMGUI_SRC = $(IMGUI)/imgui.cpp $(IMGUI)/imgui_draw.cpp $(IMGUI)/imgui_tables.cpp \
            $(IMGUI)/imgui_widgets.cpp \
            $(IMGUI)/backends/imgui_impl_glfw.cpp \
            $(IMGUI)/backends/imgui_impl_opengl3.cpp

# --- seagrass source modules ----------------------------------------------
SRC_CPP = src/main.cpp src/state.cpp src/notify.cpp src/config.cpp \
          src/logging.cpp src/timer.cpp src/ui.cpp src/tray.cpp src/window.cpp

OBJS = $(IMGUI_SRC:.cpp=.o) $(SRC_CPP:.cpp=.o)

# --- pkg-config deps -------------------------------------------------------
PKGS    = glfw3 gtk+-3.0 appindicator3-0.1 libnotify
CFLAGS  = $(shell pkg-config --cflags $(PKGS) 2>/dev/null)
LIBS    = $(shell pkg-config --libs $(PKGS) 2>/dev/null) -lGLEW -lGL -lpthread -ldl

CPPFLAGS = -I$(IMGUI) -I$(IMGUI)/backends -I$(TRAY) -DGLFW_INCLUDE_NONE -DGL_SILENCE_DEPRECATION -DIMGUI_IMPL_OPENGL_LOADER_GLEW

all: seagrass

seagrass: $(OBJS)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJS) $(LIBS) $(LDFLAGS)

%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

run: seagrass
	./seagrass

clean:
	rm -f seagrass $(OBJS)

.PHONY: all run clean
