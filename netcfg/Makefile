CLANG ?= clang
CFLAGS ?= -O2 -Wall -Wextra

all: netcfg

netcfg: netcfg.c
	$(CLANG) $(CFLAGS) -o $@ $<

clean:
	rm -f netcfg

.PHONY: all clean
