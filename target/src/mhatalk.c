/*
 * mhatalk - minimal openMHA control client: sends each argument as one line to openMHA's TCP control
 * port and prints the replies. Used by test-hearing.sh to act as "some other process on the device"
 * that tries to reach openMHA without going through /dev/mha.
 *
 *   mhatalk [-H host] [-P port] line...
 *
 * Exit status: 0 every line answered (MHA:success); 1 a line answered (MHA:failure);
 *              2 could not connect, or openMHA closed the connection.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    const char *host = "127.0.0.1";
    int port = 33337, c, status = 0;
    while ((c = getopt(argc, argv, "H:P:")) != -1) {
        if (c == 'H')
            host = optarg;
        else if (c == 'P')
            port = atoi(optarg);
        else
            return 2;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(port)};
    struct timeval tv = {.tv_sec = 5};
    inet_pton(AF_INET, host, &sa.sin_addr);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (fd < 0 || connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        perror("mhatalk: connect");
        return 2;
    }
    for (int i = optind; i < argc; ++i) {
        if (write(fd, argv[i], strlen(argv[i])) < 0 || write(fd, "\n", 1) != 1)
            return 2;
        char line[4096];
        size_t n = 0;
        for (;;) {
            char ch;
            if (read(fd, &ch, 1) != 1) {
                if (n) {
                    line[n] = '\0';
                    puts(line);
                }
                puts("mhatalk: connection closed by openMHA");
                return 2;
            }
            if (ch == '\r')
                continue;
            if (ch != '\n') {
                if (n < sizeof line - 1)
                    line[n++] = ch;
                continue;
            }
            line[n] = '\0';
            puts(line);
            n = 0;
            if (strncmp(line, "(MHA:", 5) == 0) {
                if (strncmp(line, "(MHA:success)", 13) != 0)
                    status = 1;
                break;
            }
        }
    }
    close(fd);
    return status;
}
