CC      = gcc
CFLAGS  = -O2 -Wall -Wextra -pthread -std=c11
TARGETS = roller_coaster baboons h2o

.PHONY: all test clean dirs

all: $(TARGETS)

roller_coaster: roller_coaster.c
	$(CC) $(CFLAGS) $< -o $@

baboons: baboons.c
	$(CC) $(CFLAGS) $< -o $@

h2o: h2o.c
	$(CC) $(CFLAGS) $< -o $@

dirs:
	mkdir -p resultados

test: all dirs
	./h2o HOH
	./h2o OOHHHH
	./roller_coaster -m 1 -C 4 -R 2 -n 8
	./roller_coaster -m 3 -C 4 -R 2 -n 12
	./baboons -a 4 -b 4 -k 2 -t 20000

clean:
	rm -f $(TARGETS) resultados/*.csv resultados/*.log
