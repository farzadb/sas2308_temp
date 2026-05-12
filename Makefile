CC      = gcc
CFLAGS  = -Wall -Wextra -O2 -std=c99

sas2308_temp: sas2308_temp.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f sas2308_temp

.PHONY: clean
