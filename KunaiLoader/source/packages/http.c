#include "catalog.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#ifdef GEKKO
#include <network.h>
#include <errno.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#define net_socket socket
#define net_connect connect
#define net_write write
#define net_read read
#define net_close close
#define net_select select
#endif

// HTTP/1.0 also allows a response delimited by closing the connection.
static int content_length(char *header, size_t limit)
{
    if (strncmp(header, "HTTP/1.0 200 ", 13) && strncmp(header, "HTTP/1.1 200 ", 13))
        return -1;
    int length = -2;
    char *line = strstr(header, "\r\n");
    while (line && line[2]) {
        line += 2;
        char *end = strstr(line, "\r\n");
        if (!end)
            return -1;
        *end = 0;
        if (!strncasecmp(line, "Content-Length:", 15)) {
            char *p = line + 15;
            while (*p == ' ' || *p == '\t')
                ++p;
            if (length != -2 || !*p)
                return -1;
            length = 0;
            for (; *p; ++p) {
                if (*p < '0' || *p > '9')
                    return -1;
                length = length * 10 + *p - '0';
                if ((size_t)length > limit)
                    return -1;
            }
        } else if (!strncasecmp(line, "Transfer-Encoding:", 18) ||
                   !strncasecmp(line, "Content-Encoding:", 17)) {
            return -1;
        }
        line = end;
    }
    return length;
}

// libogc2's SO_RCVTIMEO does not cover the blocking TCP mailbox read.
static int receive(int fd, void *data, size_t size)
{
    struct timeval timeout = {.tv_sec = 5};
    fd_set readers;
    FD_ZERO(&readers);
    FD_SET(fd, &readers);
    if (net_select(fd + 1, &readers, NULL, NULL, &timeout) <= 0)
        return -1;
    int n = net_read(fd, data, size);
#ifdef GEKKO
    // libogc2 maps lwIP ERR_CLSD to -ENOTCONN on TCP EOF.
    if (n == -ENOTCONN)
        return 0;
#endif
    return n;
}

int http_get(const char *ip, unsigned port, const char *host, const char *prefix, const char *file,
             void *output, size_t limit, bool (*progress)(size_t))
{
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(port)};
#ifdef GEKKO
    addr.sin_len = sizeof(addr);
#endif
    if (!inet_aton(ip, &addr.sin_addr) || limit > DOL_LIMIT)
        return -1;
    int fd = net_socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    int result = -1;
    if (fd >= FD_SETSIZE)
        goto done;
    char buf[4096];
    int len = snprintf(
        buf, sizeof(buf),
        "GET %s%s HTTP/1.0\r\nHost: %s\r\nUser-Agent: KunaiLoader/1.0\r\nConnection: close\r\n\r\n",
        prefix, file, host);
    if (len <= 0 || (size_t)len >= sizeof(buf) ||
        net_connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0)
        goto done;
    for (int sent = 0; sent < len;) {
        int n = net_write(fd, buf + sent, len - sent);
        if (n <= 0)
            goto done;
        sent += n;
    }
    size_t used = 0;
    char *body;
    do {
        int n = receive(fd, buf + used, sizeof(buf) - used - 1);
        if (n <= 0)
            goto done;
        used += n;
        buf[used] = 0;
        body = strstr(buf, "\r\n\r\n");
        if (!body && used == sizeof(buf) - 1)
            goto done;
    } while (!body);
    body[2] = 0;
    int length = content_length(buf, limit);
    body += 4;
    size_t received = used - (body - buf);
    bool until_close = length == -2;
    if (until_close)
        length = limit;
    if (length <= 0 || received > (size_t)length)
        goto done;
    memcpy(output, body, received);
    while (received < (size_t)length) {
        if (progress && !progress(received))
            goto done;
        size_t left = length - received;
        int n = receive(fd, (unsigned char *)output + received, left > 8192 ? 8192 : left);
        if (!n && until_close) {
            result = received;
            goto done;
        }
        if (n <= 0)
            goto done;
        received += n;
    }
    if (!until_close || receive(fd, buf, 1) == 0)
        result = length;
done:
    net_close(fd);
    return result;
}
