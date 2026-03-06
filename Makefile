build: src/main.c
	@gcc -o bin/main src/main.c `pkg-config --cflags --libs gtk4` -lX11 -lXfixes -lXtst

run: build
	@./bin/main

clean:
	@rm -f bin/main
