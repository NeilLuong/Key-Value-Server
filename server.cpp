// C standard library
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>

// POSIX
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/ip.h>
#include <netinet/in.h>
#include <poll.h>
#include <fcntl.h>

// C++ standard library
#include <vector>
#include <string>
#include <map>

// Hashtable
#include "hash_table.h"

// address of struct = address of member - offset of that member in the struct
// used for intrusive data structure
#define container_of(ptr, T, member) \
    ((T *)((char *)(ptr)-offsetof(T, member)))

typedef std::vector<uint8_t> Buffer;

const size_t k_max_msg = 8192;
const size_t k_max_args = 200 * 1000;

// Enum
enum
{
    RES_OK = 0,
    RES_ERR = 1, // error
    RES_NX = 2,  // key not found
};

enum {
    TAG_NIL = 0,    // nil
    TAG_ERR = 1,    // error code + msg
    TAG_STR = 2,    // string
    TAG_INT = 3,    // int64
    TAG_DBL = 4,    // double
    TAG_ARR = 5,    // array
};

enum {
    ERR_UNKNOWN = 1,    // unknown command
    ERR_TOO_BIG = 2,    // response too big
};

// Structs
struct Conn
{
    int fd = -1;
    bool want_read = false;
    bool want_write = false;
    bool want_close = false;

    Buffer incoming;
    Buffer outgoing;
};

static struct {
    HMap db;
} g_data;

struct Entry {
    struct HNode node;
    std::string key;
    std::string value;
};

// Functions declaration
[[maybe_unused]] static void msg(const char *msg);
static bool entry_eq(HNode *lhs, HNode *rhs);
static bool try_one_request(Conn *conn);
static void die(const char *msg);
static void fd_set_nb(int fd);
static void buf_append(std::vector<uint8_t> &buf, const uint8_t *data, size_t len);
static void buf_consume(std::vector<uint8_t> &buf, size_t n);
static bool read_u32(const uint8_t *&cur, const uint8_t *end, uint32_t *out);
static bool read_str(const uint8_t *&cur, const uint8_t *end, size_t n, std::string &out);
static void handle_write(Conn *conn);
static void handle_read(Conn *conn);
static int32_t parse_req(const uint8_t *data, size_t size, std::vector<std::string> &out);
static void do_request(std::vector<std::string> &cmd, Buffer &out);
static bool try_one_request(Conn *conn);
static Conn *handle_accept(int fd);
static void do_get(std::vector<std::string> &cmd, Buffer &out);
static void do_set(std::vector<std::string>& cmd, Buffer& out);
static void do_del(std::vector<std::string>& cmd, Buffer& out);



static void buf_append_u8(Buffer &out, uint8_t data) {
    out.push_back(data);
}

static void buf_append_u32(Buffer &out, uint32_t data) {
    buf_append(out, (const uint8_t *)&data, 4);
}

static void buf_append_i64(Buffer &buf, int64_t data) {
    buf_append(buf, (const uint8_t *)&data, 8);
}

static void buf_append_dbl(Buffer &buf, double data) {
    buf_append(buf, (const uint8_t *)&data, 8);
}

static void out_nil(Buffer &out) {
    buf_append_u8(out, TAG_NIL);
}


static void out_str(Buffer &out, const char *s, size_t size) {
    buf_append_u8(out, TAG_STR);
    buf_append_u32(out, size);
    buf_append(out, (uint8_t*)s, size);
}

static void out_int(Buffer &out, int64_t val) {
    buf_append_u8(out, TAG_INT);
    buf_append_i64(out, val);
}

[[maybe_unused]]static void out_dbl(Buffer &out, double val) {
    buf_append_u8(out, TAG_DBL);
    buf_append_dbl(out, val);
}

static void out_err(Buffer &out, uint32_t code, const std::string &msg) {
    buf_append_u8(out, TAG_ERR);
    buf_append_u32(out, code);
    buf_append_u32(out, msg.size());
    buf_append(out, (uint8_t*)msg.data(), msg.size());
}

[[maybe_unused]]static void out_arr(Buffer &out, uint32_t n) {
    buf_append_u8(out, TAG_ARR);
    buf_append_u32(out, n);
}

//FNV hash
static uint64_t str_hash(const uint8_t *data, size_t len) {
    uint32_t h = 0x811C9DC5;
    for (size_t i = 0; i < len; i++) {
        h = (h + data[i]) * 0x01000193;
    }
    return h;
}

static bool entry_eq(HNode *lhs, HNode *rhs) {
    struct Entry* l = container_of(lhs, struct Entry, node);
    struct Entry* r = container_of(rhs, struct Entry, node);
    return l->key == r->key;
}

static void do_get(std::vector<std::string> &cmd, Buffer&out) {
    Entry key;
    key.key.swap(cmd[1]);
    key.node.hcode = str_hash((uint8_t *)key.key.data(), key.key.size());

    HNode* node = hm_lookup(&g_data.db, &key.node, &entry_eq);
    if (!node) {
        out_nil(out);
        return;
    }

    const std::string &val = container_of(node, Entry, node)->value;
    return out_str(out, val.data(), val.size());
}

static void do_set(std::vector<std::string>& cmd, Buffer& out) {
    Entry entry;
    entry.key.swap(cmd[1]);
    entry.node.hcode = str_hash((uint8_t *)entry.key.data(), entry.key.size());

    HNode* node = hm_lookup(&g_data.db, &entry.node, &entry_eq);
    if (node) {
        container_of(node, struct Entry, node)->value.swap(cmd[2]);
    } else {
        Entry *newEntry = new Entry();
        newEntry->key.swap(entry.key);
        newEntry->node.hcode = entry.node.hcode;
        newEntry->value.swap(cmd[2]);
        hm_insert(&g_data.db, &newEntry->node);
    }

    out_nil(out);
}

static void do_del(std::vector<std::string>& cmd, Buffer& out) {
    Entry entry;
    entry.key.swap(cmd[1]);
    entry.node.hcode = str_hash((uint8_t*)entry.key.data(), entry.key.size());
    HNode* node = hm_delete(&g_data.db, &entry.node, &entry_eq);
    if (node) {
        delete container_of(node, struct Entry, node);
        out_int(out, 1);

    } else {
        out_int(out, 0);
    }

    
}


static void die(const char *msg)
{
    int err = errno;
    fprintf(stderr, "[%d] %s\n", err, msg);
    abort();
}

static void fd_set_nb(int fd)
{
    errno = 0;
    int flags = fcntl(fd, F_GETFL, 0);
    if (errno)
    {
        die("fcntl error");
        return;
    }

    flags |= O_NONBLOCK;

    errno = 0;
    (void)fcntl(fd, F_SETFL, flags);
    if (errno)
    {
        die("fcntl error");
    }
}

// append to the back
static void buf_append(std::vector<uint8_t> &buf, const uint8_t *data, size_t len)
{
    buf.insert(buf.end(), data, data + len);
}
// remove from the front
static void buf_consume(std::vector<uint8_t> &buf, size_t n)
{
    buf.erase(buf.begin(), buf.begin() + n);
}

static bool read_u32(const uint8_t *&cur, const uint8_t *end, uint32_t *out)
{
    if (!out || cur + 4 > end)
    {
        return false;
    }
    memcpy(out, cur, 4);
    return true;
}

static bool read_str(const uint8_t *&cur, const uint8_t *end, size_t n, std::string &out)
{
    if (cur + n > end)
    {
        return false;
    }
    out.assign(cur, cur + n);
    return true;
}

static void handle_write(Conn *conn)
{
    ssize_t rv = write(conn->fd, conn->outgoing.data(), conn->outgoing.size());
    if (rv < 0 && errno == EAGAIN)
    {
        return; // actually not ready
    }

    if (rv < 0)
    {
        msg("write() error");
        conn->want_close = true; // error handling
        return;
    }

    buf_consume(conn->outgoing, (size_t)rv);

    if (conn->outgoing.size() == 0)
    { // all data written
        conn->want_read = true;
        conn->want_write = false;
    } // else: want write
}

static void handle_read(Conn *conn)
{
    uint8_t buf[64 * 1024];
    ssize_t rv = read(conn->fd, buf, sizeof(buf));
    if (rv < 0 && errno == EAGAIN)
    {
        return; // try again later
    }

    if (rv < 0)
    { // handle IO error (rv < 0) or EOF (rv == 0)
        msg("read() error");
        conn->want_close = true;
        return;
    }

    // handle EOF
    if (rv == 0)
    {
        if (conn->incoming.size() == 0)
        {
            msg("client closed");
        }
        else
        {
            msg("unexpected EOF");
        }
        conn->want_close = true;
        return; // want close
    }

    buf_append(conn->incoming, buf, (size_t)rv);

    while (try_one_request(conn))
    {
    }

    if (conn->outgoing.size() > 0)
    { // has a response
        conn->want_read = false;
        conn->want_write = true;
        handle_write(conn);
    } // else: want read
}

static int32_t parse_req(const uint8_t *data, size_t size, std::vector<std::string> &out)
{
    const uint8_t *end_of_payload = data + size;
    uint32_t n = 0;
    if (!read_u32(data, end_of_payload, &n))
    {
        msg("cannot read how many pairs");
        return -1;
    }
    data += 4;

    if (n > k_max_args)
    {
        msg("too many pairs");
        return -1;
    }

    for (auto i = 0; i < (int)n; i++)
    {
        uint32_t msglen = 0;
        if (!read_u32(data, end_of_payload, &msglen))
        {
            msg("failed to read");
            return -1;
        }

        if (msglen > k_max_msg)
        {
            msg("ignore this msg because too long");
            // If the middle message is too long, this program breaks catastrophically
            return -1;
        }

        data += 4;

        std::string actual_msg = {};
        if (!read_str(data, end_of_payload, msglen, actual_msg))
        {
            msg("failed to read");
            return -1;
        }

        out.push_back(actual_msg);
        data += msglen;
    }

    if (data != end_of_payload)
    {
        return -1; // trailing garbage
    }

    return 0;
}


static void do_request(std::vector<std::string> &cmd, Buffer &out)
{
    if (cmd.size() == 2 && cmd[0] == "get")
    {
        return do_get(cmd, out);
    }
    else if (cmd.size() == 3 && cmd[0] == "set")
    {
        return do_set(cmd, out);
    }
    else if (cmd.size() == 2 && cmd[0] == "del")
    {
        return do_del(cmd, out);
    }
    else
    {
        out_err(out, ERR_UNKNOWN, "unrecognized command"); // unrecognized command
    }
}

static void response_begin(Buffer &out, size_t *header) {
    *header = out.size();       // messege header position
    buf_append_u32(out, 0);     // reserve space
}
static size_t response_size(Buffer &out, size_t header) {
    return out.size() - header - 4;
}
static void response_end(Buffer &out, size_t header) {
    size_t msg_size = response_size(out, header);
    if (msg_size > k_max_msg) {
        out.resize(header + 4);
        out_err(out, ERR_TOO_BIG, "response is too big.");
        msg_size = response_size(out, header);
    }
    // message header
    uint32_t len = (uint32_t)msg_size;
    memcpy(&out[header], &len, 4);
}

static bool try_one_request(Conn *conn)
{
    if (conn->incoming.size() < 4)
    {
        return false;
    }

    uint32_t len = 0;
    memcpy(&len, conn->incoming.data(), 4);
    if (len > k_max_msg)
    {
        msg("too long");
        conn->want_close = true;
        return false;
    }
    if (conn->incoming.size() < 4 + len)
    {
        return false;
    }

    const uint8_t *request = &conn->incoming[4];

    // got one request, do some application logic
    std::vector<std::string> cmd;
    if (parse_req(request, len, cmd) < 0)
    {
        msg("bad request");
        conn->want_close = true;
        return false; // want close
    }


    size_t header_pos = 0;
    response_begin(conn->outgoing, &header_pos);
    do_request(cmd, conn->outgoing);
    response_end(conn->outgoing, header_pos);

    buf_consume(conn->incoming, 4 + len);
    return true;
}



static Conn *handle_accept(int fd)
{
    struct sockaddr_in client_addr = {};
    socklen_t addrlen = sizeof(client_addr);
    int connfd = accept(fd, (struct sockaddr *)&client_addr, &addrlen);
    if (connfd < 0)
    {
        return NULL;
    }

    uint32_t ip = client_addr.sin_addr.s_addr;
    fprintf(stderr, "new client from %u.%u.%u.%u:%u\n",
            ip & 255, (ip >> 8) & 255, (ip >> 16) & 255, ip >> 24,
            ntohs(client_addr.sin_port));

    fd_set_nb(connfd);
    Conn *conn = new Conn();
    conn->fd = connfd;
    conn->want_read = true;
    return conn;
}

[[maybe_unused]] static void msg(const char *msg)
{
    fprintf(stderr, "%s\n", msg);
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

    // set the listen fd to nonblocking mode
    fd_set_nb(fd);

    rv = listen(fd, SOMAXCONN);

    std::vector<Conn *> fd2conn;
    // why one pointer and one struct
    std::vector<struct pollfd> poll_args;
    while (true)
    {
        poll_args.clear();

        // first is the listening socket
        struct pollfd pfd = {fd, POLLIN, 0};
        poll_args.push_back(pfd);

        // the rest are connection sockets
        for (auto *conn : fd2conn)
        {
            if (!conn)
            {
                continue;
            }

            struct pollfd pfd = {conn->fd, POLLERR, 0};
            if (conn->want_read)
            {
                pfd.events |= POLLIN;
            }

            if (conn->want_write)
            {
                pfd.events |= POLLOUT;
            }

            poll_args.push_back(pfd);
        }

        int rv = poll(poll_args.data(), poll_args.size(), -1);
        if (rv < 0 && errno == EINTR)
        {
            continue; // not an error
        }

        if (rv < 0)
        {
            die("poll");
        }

        if (poll_args[0].revents)
        {
            if (Conn *conn = handle_accept(fd))
            {
                if (fd2conn.size() <= static_cast<size_t>(conn->fd))
                {
                    fd2conn.resize(static_cast<size_t>(conn->fd) + 1);
                }
                fd2conn[conn->fd] = conn;
            }
        }

        for (size_t i = 1; i < poll_args.size(); i++)
        {
            uint32_t ready = poll_args[i].revents;
            Conn *conn = fd2conn[poll_args[i].fd];
            if (ready & POLLIN)
            {
                handle_read(conn);
            }

            if (ready & POLLOUT)
            {
                handle_write(conn);
            }

            if ((ready & POLLERR) || (conn->want_close))
            {
                close(conn->fd);
                fd2conn[conn->fd] = NULL;
                delete conn;
            }
        }
    }

    return 0;
}