/* Exercise internal packet I/O, including Darwin's SIGPIPE handling.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "../src/deskflow_client.c"
#ifndef _WIN32
#include <time.h>
#endif

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

static int cancelled(void) { return 1; }
static int cancel_check_count;
static int cancel_partial(void) { return ++cancel_check_count > 1; }
static void accepted(void *ud) { ++*(int *)ud; }
static int tick_twice(void *ud) { return ++*(int *)ud == 2; }
static void motion(void *ud, int16_t x, int16_t y) { (void)x; (void)y; ++*(int *)ud; }
static void button(void *ud, uint8_t id) { (void)id; ++*(int *)ud; }
#ifndef _WIN32
static int cancel_stalled_read(void) { return ++cancel_check_count > 4; }
#endif

static void check_acceptance(df_socket fd)
{
    int count = 0;
    df_client client = {0};
    client.fd = fd;
    client.cbs.on_connected = accepted;
    client.ud = &count;
    const uint8_t options[] = {0, 0, 0, 0};
    struct msg msg = {options, sizeof(options), 0};
    CHECK(handle_message(&client, "CIAK", &msg) == 0);
    CHECK(count == 0);
    CHECK(handle_message(&client, "DSOP", &msg) == 0);
    CHECK(count == 1);
    msg.pos = 0;
    CHECK(handle_message(&client, "DSOP", &msg) == 0);
    CHECK(count == 1);
    client.accepted = 0;
    msg.len = 3;
    msg.pos = 0;
    CHECK(handle_message(&client, "DSOP", &msg) == -1);
    CHECK(count == 1);
    CHECK(handle_message(&client, "EUNK", &msg) == -1);
    struct msg empty = {0};
    CHECK(handle_message(&client, "EUNK", &empty) == DF_RUN_UNKNOWN_SCREEN);
    client.accepted = 1;
    CHECK(handle_message(&client, "EUNK", &empty) == -1);
    CHECK(count == 1);
}

static void check_resize(df_socket fd, df_socket peer)
{
    int count = 0;
    df_client c = {0};
    c.fd = fd; c.ud = &count; c.screen_w = 1080; c.screen_h = 1920;
    c.cbs.on_mouse_move = c.cbs.on_mouse_rel_move = c.cbs.on_mouse_wheel = motion;
    c.cbs.on_mouse_down = c.cbs.on_mouse_up = button;
    CHECK(df_client_resize(&c, 1920, 1080) == 1); // Cannot race the initial handshake.
    c.accepted = 1;
    CHECK(df_client_resize(&c, 0, 1080) == -1 && df_client_resize(&c, 1080, 32768) == -1);
    CHECK(df_client_resize(&c, 1080, 1920) == 0 && df_socket_wait_timeout(peer, 0) == 0);
    CHECK(df_client_resize(&c, 1920, 1080) == 0 && c.resizing);
    uint8_t *data = NULL;
    CHECK(recv_packet(peer, &data) == 18 && !memcmp(data, "DINF", 4));
    CHECK(data[8] == 7 && data[9] == 128 && data[10] == 4 && data[11] == 56);
    free(data);
    CHECK(df_client_resize(&c, 1080, 1920) == 1); // Serialize rapid changes until CIAK.
    const uint8_t coords[] = {0, 100, 0, 100};
    const char *codes[] = {"DMMV", "DMRM", "DMWM", "DMDN", "DMUP"};
    for (unsigned i = 0; i < 5; ++i) {
        struct msg m = {coords, sizeof(coords), 0};
        CHECK(handle_message(&c, codes[i], &m) == 0);
    }
    CHECK(count == 1); // Release is never gated; stale motion/press/wheel is.
    struct msg empty = {NULL, 0, 0};
    CHECK(handle_message(&c, "CIAK", &empty) == 0 && !c.resizing);
    struct msg move = {coords, sizeof(coords), 0};
    CHECK(handle_message(&c, "DMMV", &move) == 0 && count == 2);
    CHECK(df_client_resize(&c, 1080, 1920) == 0);
    CHECK(recv_packet(peer, &data) == 18); free(data);
    CHECK(handle_message(&c, "QINF", &empty) == 0);
    CHECK(recv_packet(peer, &data) == 18 && data[8] == 4 && data[9] == 56); free(data);
    CHECK(handle_message(&c, "CIAK", &empty) == 0 && c.resizing);
    CHECK(handle_message(&c, "CIAK", &empty) == 0 && !c.resizing);
    CHECK(c.accepted == 1 && df_socket_wait_timeout(peer, 0) == 0);
}

static void language_key_down(void *ud, uint32_t keyid, uint16_t mask,
                              uint16_t button, const char *language)
{
    CHECK(keyid == '@' && mask == 0 && button == 42);
    *(int *)ud += language && strcmp(language, "de") == 0 ? 10 : 1;
}

static void check_languages(df_socket fd, df_socket peer)
{
    const uint8_t compact[] = {0, 0, 0, 4, 'e', 'n', 'd', 'e'};
    const uint8_t comma[] = {0, 0, 0, 5, 'e', 'n', ',', 'd', 'e'};
    const uint8_t invalid[] = {0, 0, 0, 3, 'e', 'n', ','};
    char list[DF_LANGUAGE_LIST_SIZE];
    struct msg m = {compact, sizeof(compact), 0};
    CHECK(read_languages(&m, list) && strcmp(list, "en,de") == 0);
    m = (struct msg){comma, sizeof(comma), 0};
    CHECK(read_languages(&m, list) && strcmp(list, "en,de") == 0);
    m = (struct msg){invalid, sizeof(invalid), 0};
    CHECK(!read_languages(&m, list));
    m = (struct msg){compact, sizeof(compact) - 1, 0};
    CHECK(!read_languages(&m, list));

    int count = 0;
    df_client c = {0};
    c.fd = fd; c.proto_minor = 8; c.ud = &count; c.cbs.on_key_down = language_key_down;
    CHECK(send_packet(peer, "LSYN\0\0\0\4ende", 12) == 0);
    CHECK(send_packet(peer, "LSYN\0\0\0\4en", 10) == 0); /* Truncated language list. */
    CHECK(send_packet(peer, "DKDL\0@\0\0\0\052\0\0\0\2de", 16) == 0);
    CHECK(send_packet(peer, "DKDL\0@\0\0\0\052\0\0\0\0", 14) == 0);
    CHECK(send_packet(peer, "DKDN\0@\0\0\0\052", 10) == 0);
    CHECK(send_packet(peer, "CBYE", 4) == 0);
    CHECK(df_client_run(&c, NULL) == DF_RUN_PEER_CLOSED && count == 12);
    for (int i = 0; i < 5; ++i) {
        uint8_t *reply = NULL;
        CHECK(recv_packet(peer, &reply) == 4 && !memcmp(reply, "CNOP", 4));
        free(reply);
    }
}

int main(void)
{
    CHECK(df_socket_init() == 0);
    df_socket fds[2];
#ifdef _WIN32
    /* Winsock has no socketpair(): connect two TCP sockets via loopback. */
    df_socket listener = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(listener != DF_INVALID_SOCKET);
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    CHECK(bind(listener, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    CHECK(listen(listener, 1) == 0);
    int addrlen = sizeof(addr);
    CHECK(getsockname(listener, (struct sockaddr *)&addr, &addrlen) == 0);
    fds[0] = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(fds[0] != DF_INVALID_SOCKET);
    CHECK(connect(fds[0], (struct sockaddr *)&addr, sizeof(addr)) == 0);
    fds[1] = accept(listener, NULL, NULL);
    CHECK(fds[1] != DF_INVALID_SOCKET);
    df_close_socket(listener);
#else
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
#endif
    CHECK(socket_suppress_sigpipe(fds[0]) == 0);
    CHECK(socket_suppress_sigpipe(fds[1]) == 0);
    check_acceptance(fds[0]);
    check_resize(fds[0], fds[1]);
    check_languages(fds[0], fds[1]);
    df_client_set_stop_check(cancelled);
    uint8_t cancelled_byte;
    CHECK(io_read_full(fds[0], &cancelled_byte, 1) == -1);
    df_client_set_stop_check(NULL);

    /* A peer that sends only half a header must not prevent GUI cancellation. */
    const uint8_t partial_header[] = {0, 0};
    CHECK(io_write_full(fds[1], partial_header, sizeof(partial_header)) == 0);
    df_client_set_stop_check(cancel_partial);
    uint8_t *partial_payload = NULL;
    CHECK(recv_packet(fds[0], &partial_payload) == DF_RUN_IO_ERROR);
    CHECK(partial_payload == NULL);
    df_client_set_stop_check(NULL);

    CHECK(send_packet(fds[0], "CALV", 4) == 0);
    uint8_t wire[8];
    const uint8_t expected[] = {0, 0, 0, 4, 'C', 'A', 'L', 'V'};
    CHECK(io_read_full(fds[1], wire, sizeof(wire)) == 1);
    CHECK(memcmp(wire, expected, sizeof(wire)) == 0);

    /* Partial writes and back-to-back packets preserve their boundaries. */
    CHECK(io_write_full(fds[1], expected, 2) == 0);
    CHECK(io_write_full(fds[1], expected + 2, sizeof(expected) - 2) == 0);
    CHECK(send_packet(fds[1], "CNOP", 4) == 0);
    uint8_t *payload = NULL;
    CHECK(recv_packet(fds[0], &payload) == 4);
    CHECK(memcmp(payload, "CALV", 4) == 0);
    free(payload);
    CHECK(recv_packet(fds[0], &payload) == 4);
    CHECK(memcmp(payload, "CNOP", 4) == 0);
    free(payload);

    /* The asynchronous transport pump must run between packets, not only
     * after a 500ms idle timeout. A CALV already queued on TCP exercises this. */
    int ticks = 0;
    df_client pumped = {0};
    pumped.fd = fds[0];
    pumped.ud = &ticks;
    pumped.cbs.on_tick = tick_twice;
    pumped.cbs.tick_interval_ms = 5;
    CHECK(send_packet(fds[1], "CALV", 4) == 0);
    CHECK(df_client_run(&pumped, NULL) == 0);
    CHECK(ticks == 2);
    CHECK(recv_packet(fds[1], &payload) == 4);
    CHECK(memcmp(payload, "CALV", 4) == 0);
    free(payload);
    CHECK(recv_packet(fds[1], &payload) == 4);
    CHECK(memcmp(payload, "CNOP", 4) == 0);
    free(payload);

#ifndef _WIN32
    /* A stalled packet must keep pumping transport/cancellation checks at the
     * configured cadence, not freeze a queued key release for 500ms. */
    CHECK(io_write_full(fds[1], partial_header, sizeof(partial_header)) == 0);
    df_client stalled = {0};
    stalled.fd = fds[0];
    stalled.cbs.tick_interval_ms = 1;
    cancel_check_count = 0;
    df_client_set_stop_check(cancel_stalled_read);
    struct timespec start, end;
    CHECK(clock_gettime(CLOCK_MONOTONIC, &start) == 0);
    CHECK(df_client_run(&stalled, NULL) == -1);
    CHECK(clock_gettime(CLOCK_MONOTONIC, &end) == 0);
    CHECK((end.tv_sec - start.tv_sec) * 1000000000LL + end.tv_nsec - start.tv_nsec < 250000000);
    df_client_set_stop_check(NULL);
#endif

    /* Shut down the writer while keeping the peer open for an EOF check. */
#ifdef _WIN32
    CHECK(shutdown(fds[1], SD_SEND) == 0);
#else
    CHECK(shutdown(fds[1], SHUT_WR) == 0);
#endif
    CHECK(io_read_full(fds[0], wire, 1) == 0);
#ifndef _WIN32
    close(fds[1]);
    /* Keep SIGPIPE at its default: a regression terminates this test. */
    CHECK(signal(SIGPIPE, SIG_DFL) != SIG_ERR);
    CHECK(send_packet(fds[0], "CNOP", 4) == -1);
    CHECK(errno == EPIPE);
#else
    /* Windows reports a socket error instead of raising SIGPIPE. */
    CHECK(shutdown(fds[0], SD_SEND) == 0);
    CHECK(send_packet(fds[0], "CNOP", 4) == -1);
    df_close_socket(fds[1]);
#endif
    df_close_socket(fds[0]);
    df_socket_cleanup();
    puts("PASS: packet framing, EOF and disconnected socket writes");
    return 0;
}
