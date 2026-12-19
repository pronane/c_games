# shared/arena_intent - portable team intent layer tests (#782)
CC ?= cc
CFLAGS ?= -std=c99 -O2 -Wall -Wextra -ffp-contract=off

test: test_intent_core
	./test_intent_core

test-write: test_intent_core
	./test_intent_core --write intent-evidence.json

test_intent_core: test_intent_core.c intent_core.h formations_gaelic.h formations_aussie.h
	$(CC) $(CFLAGS) -o $@ test_intent_core.c -lm

clean:
	rm -f test_intent_core intent-evidence.json

.PHONY: test test-write clean
