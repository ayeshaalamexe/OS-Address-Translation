CC = gcc
CFLAGS = -Wall -Wextra -pedantic

all: translate step1 step2 step3 step4 step5

translate: address_translation.c
	$(CC) $(CFLAGS) -o translate address_translation.c
step1: step1_bitfields.c
	$(CC) $(CFLAGS) -o step1 step1_bitfields.c
step2: step2_ia32_translate.c
	$(CC) $(CFLAGS) -o step2 step2_ia32_translate.c
step3: step3_tlb.c
	$(CC) $(CFLAGS) -o step3 step3_tlb.c
step4: step4_pae.c
	$(CC) $(CFLAGS) -o step4 step4_pae.c
step5: step5_x86_64.c
	$(CC) $(CFLAGS) -o step5 step5_x86_64.c

test: translate
	bash tests/run_tests.sh

clean:
	rm -f translate step1 step2 step3 step4 step5 tlb_experiment.csv
