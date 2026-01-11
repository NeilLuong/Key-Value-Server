#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/ip.h>
#include <netinet/in.h>

const size_t k_max_msg = 8192;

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

static void msg(const char *msg)
{
    fprintf(stderr, "%s\n", msg);
}

static int32_t handle_request(int connfd)
{
    char rbuf[4];

    int32_t rb = read_full(connfd, rbuf, 4);
    if (rb < 0)
    {
        msg("read_full() err");
        return rb;
    }

    uint32_t msg_length = 0;
    memcpy(&msg_length, rbuf, 4);
    if ((size_t)msg_length > k_max_msg)
    {
        msg("msg too long");
        return -1;
    }

    char rbbuf[k_max_msg + 1];
    int32_t rbb = read_full(connfd, rbbuf, msg_length);
    if (rbb < 0)
    {
        msg("read_full() body failed");
        return rbb;
    }

    rbbuf[msg_length] = '\0';

    printf("client says: %s\n", rbbuf);

    char wbbuf[] = "OK";
    uint32_t response_length = (uint32_t)strlen(wbbuf);
    char wbuf[4 + sizeof(wbbuf)];
    memcpy(wbuf, &response_length, 4);
    memcpy(&wbuf[4], wbbuf, response_length);

    int32_t wb = write_all(connfd, wbuf, 4 + response_length);
    if (wb < 0)
    {
        msg("write_all() failed");
        return wb;
    }

    return 0;
}

// static void do_something(int connfd)
// {
//     char rbuf[64] = {};
//     ssize_t n = read(connfd, rbuf, sizeof(rbuf) - 1);
//     if (n < 0)
//     {
//         msg("read() error");
//         return;
//     }
//     printf("client says: %s\n", rbuf);

//     char wbuf[] = "Hello World";
//     ssize_t wn = write(connfd, wbuf, strlen(wbuf));
//     if (wn < 0)
//     {
//         msg("write() error");
//         return;
//     }
// }

static void die(const char *msg)
{
    int err = errno;
    fprintf(stderr, "[%d] %s\n", err, msg);
    abort();
}

int main()
{
    fprintf(stdout, "Server is running...\n");

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
    {
        die("socket()");
    }

    int val = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &val, sizeof(val));

    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(1234);
    addr.sin_addr.s_addr = htonl(0);
    int rv = bind(fd, (const struct sockaddr *)&addr, sizeof(addr));
    if (rv)
    {
        die("bind();");
    }

    rv = listen(fd, SOMAXCONN);

    while (true)
    {
        struct sockaddr_in client_addr = {};
        socklen_t addrlen = sizeof(client_addr);
        int connfd = accept(fd, (struct sockaddr *)&client_addr, &addrlen);
        if (connfd < 0)
        {
            continue;
        }

        while (true) {
            printf("Hello");
            int32_t err = handle_request(connfd);
            if (err) {
                break;
            }
        }
        printf("Goodbye");
        close(connfd);
    }

    return 0;
}