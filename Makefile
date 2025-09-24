minix:
	gcc -fpreprocessed -dD -E -P main.c -o main_export.c

all:
	gcc -g -o bin/main main.c


clean:
	rm bin/main