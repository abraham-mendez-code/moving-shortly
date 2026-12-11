/*
 * listener.c : network test for MovingShortly.
 *
 * Waits for a TCP connection on port 5555 and prints every text line it
 * receives. Runs on the QNX 8.0 target. Build with:
 *     qcc -Vgcc_ntox86_64 -o listener listener.c -lsocket
 *
 * A "socket" is the operating system's handle for a network connection.
 * You use it like a file: read() and write() on it. QNX keeps its socket
 * functions in a separate library, which is why we link with -lsocket.
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <arpa/inet.h>

#define PORT 5555

int main(void)
{
    /* 1. Make a listening socket (AF_INET = IPv4, SOCK_STREAM = TCP). */
    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) { perror("socket"); return 1; }

    /* Let us restart the program right away without "address in use". */
    int yes = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);

    /* 2. Bind it to port 5555 on every network card of this machine. */
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(PORT);   /* htons: convert to network byte order */
    if (bind(server, (struct sockaddr *)&addr, sizeof addr) < 0) { perror("bind"); return 1; }

    /* 3. Start listening, then wait for the Windows side to connect. */
    if (listen(server, 1) < 0) { perror("listen"); return 1; }
    printf("listener: waiting on port %d\n", PORT);
    fflush(stdout);

    for (;;) {
        struct sockaddr_in peer;
        socklen_t peer_len = sizeof peer;
        int client = accept(server, (struct sockaddr *)&peer, &peer_len);
        if (client < 0) { perror("accept"); continue; }
        printf("listener: connection from %s\n", inet_ntoa(peer.sin_addr));

        /* 4. Read bytes and print them until the other side hangs up. */
        char buf[256];
        ssize_t n;
        while ((n = read(client, buf, sizeof buf - 1)) > 0) {
            buf[n] = '\0';          /* C strings end with a zero byte */
            printf("got: %s", buf);
            fflush(stdout);
        }
        printf("listener: connection closed\n");
        close(client);
    }
}
