# Makefile for histext2fs project

# Compiler and flags
CC = gcc
CFLAGS = -Wall -Wextra -std=c99 -g -O2
LDFLAGS = 

# Project name and target executable
TARGET = histext2fs
SOURCES = histext2fs.c ext2fs_print.c
HEADERS = ext2fs.h ext2fs_print.h

# Default target - compile all sources directly into executable
all: $(TARGET)

# Build the main executable directly from source files
$(TARGET): $(SOURCES) $(HEADERS)
	$(CC) $(CFLAGS) $(SOURCES) -o $(TARGET) $(LDFLAGS)



