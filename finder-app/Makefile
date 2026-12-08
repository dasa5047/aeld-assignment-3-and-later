CC = $(CROSS_COMPILE)gcc

all: writer

writer: writer.o
	$(CC) -Wall -Werror writer.o -o writer
writer.o: writer.c
	$(CC) -Wall -Werror writer.c -c

clean: 
	rm -f writer *.o
.PHONY: clean all