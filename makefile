all: client server db_server

client: client.c
	gcc client.c -o client

server: server.c
	gcc server.c -o server -pthread

db_server: db_server.c
	gcc db_server.c -o db_server -pthread

clean:
	rm -f client server db_server
