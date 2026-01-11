#include <stdio.h>
#include <sys/socket.h>
#include <errno.h>
#include <stdlib.h>
#include <netinet/ip.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <unistd.h>
#include <string.h>

const size_t k_max_msg = 8192;

static void msg(const char *msg)
{
    fprintf(stderr, "%s\n", msg);
}

static int32_t read_full(int fd, char *buf, size_t n)
{
    while (n > 0)
    {
        ssize_t rv = read(fd, buf, n);
        if (rv < 0)
        {
            return rv;
        }
        n -= rv;
        buf += rv;
    }

    return 0;
}

static int32_t write_all(int fd, char *buf, size_t n)
{
    while (n > 0)
    {
        ssize_t rv = write(fd, buf, n);
        if (rv < 0)
        {
            return rv;
        }
        n -= rv;
        buf += rv;
    }
    return 0;
}

static void die(const char *msg)
{
    int err = errno;
    fprintf(stderr, "[%d] %s\n", err, msg);
    abort();
}

static int32_t send_request(int connfd, const char *text)
{
    char wbuf[4 + k_max_msg];
    size_t msg_length = strlen(text);
    memcpy(wbuf, &msg_length, 4);
    memcpy(&wbuf[4], text, msg_length);

    int rv = write_all(connfd, wbuf, 4 + msg_length);
    if (rv < 0)
    {
        msg("Write to server failed");
        return rv;
    }

    char rbuf[4 + k_max_msg];
    rv = read_full(connfd, rbuf, 4);
    if (rv < 0)
    {
        msg("read from server failed");
        return rv;
    }

    uint32_t len = 0;
    memcpy(&len, rbuf, 4);
    if (len > k_max_msg)
    {
        msg("message too long");
        return -1;
    }
    rv = read_full(connfd, &rbuf[4], len);
    if (rv < 0)
    {
        msg("read from server failed");
        return rv;
    }

    rbuf[4 + len] = '\0';

    printf("Server said: %s\n", &rbuf[4]);
    return 0;
}

int main()
{
    printf("Client is running...\n");

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
    {
        die("socket() error");
    }

    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(1234);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    int rv = connect(fd, (const sockaddr *)&addr, sizeof(addr));
    if (rv < 0)
    {
        die("connect() error");
    }

    char msg[] = "Nah";

    rv = send_request(fd, msg);
    if (rv < 0) {
        die("gay");
    }
    char msg2[] = "message v2";

    rv = send_request(fd, msg2);
    if (rv < 0) {
        die("gay");
    }
    // int w = write(fd, msg, strlen(msg));
    // if (w < 0) {
    //     die("write() error");
    // }

    // char rbuf[64];
    // int rr = read(fd, rbuf, strlen(rbuf)-1);
    // if (rr < 0) {
    //     die("read() error");
    // }

    // printf("%s\n", rbuf);

    close(fd);

    return 0;
}