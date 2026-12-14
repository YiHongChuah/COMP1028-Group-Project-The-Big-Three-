CC      = gcc
CFLAGS  = -std=c11 -Wall -Wextra -O2
LDFLAGS = -lm
SRCS    = main.c common.c tokenizer.c index.c collection.c search.c persist.c bench.c

ifeq ($(OS),Windows_NT)
TARGET  = docsearch.exe
RM      = del /Q
else
TARGET  = docsearch
RM      = rm -f
endif

all: $(TARGET)

$(TARGET): $(SRCS) common.h tokenizer.h index.h collection.h search.h persist.h bench.h
	$(CC) $(CFLAGS) -o $(TARGET) $(SRCS) $(LDFLAGS)

clean:
	$(RM) $(TARGET)
