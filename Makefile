# Screen Timer — Makefile (MinGW-w64 / GNU Make)
# Usage:
#   mingw32-make -f Makefile

CXX       = g++
CXXFLAGS  = -Wall -Wextra -O2 -std=c++17 -DUNICODE -D_UNICODE
LDFLAGS   = -mwindows -static
LDLIBS    = -ladvapi32 -lgdi32 -luser32 -lgdiplus -lshell32

SRCDIR    = src
OBJDIR    = obj
BINDIR    = bin
TARGET    = $(BINDIR)/ScreenTimer.exe

# Only compile files that exist for current phase
SRCS      = $(SRCDIR)/main.cpp \
            $(SRCDIR)/timer.cpp \
            $(SRCDIR)/lockscreen.cpp \
            $(SRCDIR)/password.cpp \
            $(SRCDIR)/hook.cpp \
            $(SRCDIR)/config.cpp \
            $(SRCDIR)/registry.cpp

OBJS      = $(OBJDIR)/main.o \
            $(OBJDIR)/timer.o \
            $(OBJDIR)/lockscreen.o \
            $(OBJDIR)/password.o \
            $(OBJDIR)/hook.o \
            $(OBJDIR)/config.o \
            $(OBJDIR)/registry.o

# Default target
all: $(OBJDIR) $(BINDIR) $(TARGET)

$(OBJDIR):
	@if not exist "$(OBJDIR)" mkdir "$(OBJDIR)"

$(BINDIR):
	@if not exist "$(BINDIR)" mkdir "$(BINDIR)"

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(OBJDIR)/main.o: $(SRCDIR)/main.cpp $(SRCDIR)/timer.h $(SRCDIR)/lockscreen.h $(SRCDIR)/password.h $(SRCDIR)/config.h $(SRCDIR)/registry.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJDIR)/timer.o: $(SRCDIR)/timer.cpp $(SRCDIR)/timer.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJDIR)/lockscreen.o: $(SRCDIR)/lockscreen.cpp $(SRCDIR)/lockscreen.h $(SRCDIR)/password.h $(SRCDIR)/hook.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJDIR)/password.o: $(SRCDIR)/password.cpp $(SRCDIR)/password.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJDIR)/hook.o: $(SRCDIR)/hook.cpp $(SRCDIR)/hook.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJDIR)/config.o: $(SRCDIR)/config.cpp $(SRCDIR)/config.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

$(OBJDIR)/registry.o: $(SRCDIR)/registry.cpp $(SRCDIR)/registry.h
	$(CXX) $(CXXFLAGS) -c -o $@ $<

clean:
	@if exist "$(OBJDIR)" rmdir /s /q "$(OBJDIR)"
	@if exist "$(BINDIR)" rmdir /s /q "$(BINDIR)"

test: $(TARGET)
	./$(TARGET)

.PHONY: all clean test
