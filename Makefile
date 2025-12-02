#Makefile for findpng3

CC = gcc
CFLAGS = -Wall -std=gnu99 -g -O2 -Iinclude
LDFLAGS = -lcurl -lxml2 -lz -lm
INCLUDES = -I/usr/include/libxml2

SRCDIR = src
INCDIR = include

TARGET = findpng3

SOURCES = $(SRCDIR)/findpng3.c
HEADERS = $(INCDIR)/findpng3.h
OBJECTS = findpng3.o

all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CC) $(CFLAGS) -o $(TARGET) $(OBJECTS) $(LDFLAGS)

findpng3.o: $(SRCDIR)/findpng3.c $(HEADERS)
	$(CC) $(CFLAGS) $(INCLUDES) -c $(SRCDIR)/findpng3.c -o findpng3.o

clean:
	rm -f $(OBJECTS) $(TARGET) png_urls.txt *.log log.txt test_log.txt

.PHONY: all clean