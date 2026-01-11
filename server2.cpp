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
#include <vector>
#include <poll.h>
 #include <fcntl.h>

const size_t k_max_msg = 8192;

struct Conn {
    int fd = -1;
    bool want_read = false;
    bool want_write = false;
    bool want_close = false;

    std::vector<uint8_t> incoming;
    std::vector<uint8_t> outgoing;
};
static bool try_one_request(Conn* conn);

static void fd_set_nb(int fd) {
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
}
//append to the back
static void
buf_append(std::vector<uint8_t> &buf, const uint8_t *data, size_t len) {
    buf.insert(buf.end(), data, data + len);
}
// remove from the front
static void buf_consume(std::vector<uint8_t> &buf, size_t n) {
    buf.erase(buf.begin(), buf.begin() + n);
}

static void handle_write(Conn* conn) {
    ssize_t rv = write(conn->fd, conn->outgoing.data(), conn->outgoing.size());
    if (rv < 0) {
        conn->want_close = true;    // error handling
        return;
    }

    buf_consume(conn->outgoing, (size_t)rv);

     if (conn->outgoing.size() == 0) {   // all data written
        conn->want_read = true;
        conn->want_write = false;
    } // else: want write
}

static void handle_read(Conn* conn) {
    uint8_t buf[64*1024];
    ssize_t rv = read(conn->fd, buf, sizeof(buf));
    if (rv <= 0) {  // handle IO error (rv < 0) or EOF (rv == 0)
        conn->want_close = true;
        return;
    }

    buf_append(conn->incoming, buf, (size_t)rv);

    try_one_request(conn);

    if (conn->outgoing.size() > 0) {    // has a response
        conn->want_read = false;
        conn->want_write = true;
    }   // else: want read

}

static bool try_one_request(Conn* conn) {
    if (conn->incoming.size() < 4) {
        return false;
    }

    uint32_t len = 0;
    memcpy(&len, conn->incoming.data(), 4);
    if (len > k_max_msg) {
        conn->want_close = true;
        return false;
    }
    if (conn->incoming.size() < 4 + len) {
        return false;
    }

    const uint8_t* request = &conn->incoming[4];
    // process the parsed request
    buf_append(conn->outgoing, (const uint8_t *)&len, 4);
    buf_append(conn->outgoing, request, len);
    buf_consume(conn->incoming, 4 + len);
    return true;
}

static Conn* handle_accept(int fd) {
    struct sockaddr_in client_addr = {};
    socklen_t addrlen = sizeof(client_addr);
    int connfd = accept(fd, (struct sockaddr*)&client_addr, &addrlen);
    if (connfd < 0) {
        return NULL;
    }

    fd_set_nb(connfd);
    Conn* conn = new Conn();
    conn->fd = connfd;
    conn->want_read = true;
    return conn;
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

    
    std::vector<Conn*> fd2conn;
    // why one pointer and one struct
    std::vector<struct pollfd> poll_args;
    while (true) {
        poll_args.clear();
        
        // first is the listening socket
        struct pollfd pfd = {fd, POLLIN, 0};
        poll_args.push_back(pfd);

        // the rest are connection sockets
        for (auto* conn: fd2conn) {
            if (!conn) {
                continue;
            }

            struct pollfd pfd = {conn->fd, POLLERR, 0};
            if (conn->want_read) {
                pfd.events |= POLLIN;
            }

            if (conn->want_write) {
                pfd.events |= POLLOUT;
            }

            poll_args.push_back(pfd);
        }

        int rv = poll(poll_args.data(), poll_args.size(), -1);
        if (rv < 0 && errno == EINTR) {
            continue; // not an error
        }

        if (rv < 0) {
            die("poll");
        }

        if (poll_args[0].revents) {
            if (Conn* conn = handle_accept(fd)) {
                if (fd2conn.size() <= conn->fd) {
                    fd2conn.resize(conn->fd + 1);
                }
                fd2conn[conn->fd] = conn;
            }
        }

        for (size_t i = 1; i < poll_args.size(); i++) {
            uint32_t ready = poll_args[i].revents;
            Conn* conn = fd2conn[poll_args[i].fd];
            if (ready & POLLIN) {
                handle_read(conn);
            }

            if (ready & POLLOUT) {
                handle_write(conn);
            }

            if ((ready & POLLERR) || (conn->want_close)) {
                close(conn->fd);
                fd2conn[conn->fd] = NULL;
                delete conn;
            }
        }
    }


        
        
    

    return 0;
}