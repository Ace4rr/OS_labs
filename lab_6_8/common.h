#ifndef COMMON_H
#define COMMON_H

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <zmq.h>

inline bool set_linger(void *sock, int ms) {
    return zmq_setsockopt(sock, ZMQ_LINGER, &ms, sizeof(ms)) == 0;
}

inline bool zmq_send_str(void *sock, const std::string &s, int flags = ZMQ_DONTWAIT) {
    zmq_msg_t msg;
    if (zmq_msg_init_size(&msg, s.size()) != 0) return false;
    if (!s.empty()) std::memcpy(zmq_msg_data(&msg), s.data(), s.size());
    int rc = zmq_msg_send(&msg, sock, flags);
    if (rc == -1) {
        zmq_msg_close(&msg);
        return false;
    }
    return true;
}

inline bool zmq_recv_str(void *sock, std::string &out, int flags = ZMQ_DONTWAIT) {
    zmq_msg_t msg;
    if (zmq_msg_init(&msg) != 0) return false;
    int rc = zmq_msg_recv(&msg, sock, flags);
    if (rc == -1) {
        zmq_msg_close(&msg);
        return false;
    }
    out.assign(static_cast<const char *>(zmq_msg_data(&msg)), zmq_msg_size(&msg));
    zmq_msg_close(&msg);
    return true;
}

inline void *make_dealer_connect(void *ctx, const std::string &ep) {
    void *sock = zmq_socket(ctx, ZMQ_DEALER);
    if (!sock) {
        std::fprintf(stderr, "zmq_socket: %s\n", zmq_strerror(errno));
        return nullptr;
    }
    set_linger(sock, 0);
    if (zmq_connect(sock, ep.c_str()) != 0) {
        std::fprintf(stderr, "zmq_connect(%s): %s\n", ep.c_str(), zmq_strerror(errno));
        zmq_close(sock);
        return nullptr;
    }
    return sock;
}

inline void *make_dealer_bind(void *ctx, std::string &out_ep) {
    void *sock = zmq_socket(ctx, ZMQ_DEALER);
    if (!sock) {
        std::fprintf(stderr, "zmq_socket: %s\n", zmq_strerror(errno));
        return nullptr;
    }
    set_linger(sock, 0);
    if (zmq_bind(sock, "tcp://127.0.0.1:*") != 0) {
        std::fprintf(stderr, "zmq_bind: %s\n", zmq_strerror(errno));
        zmq_close(sock);
        return nullptr;
    }
    char buf[256];
    size_t len = sizeof(buf);
    if (zmq_getsockopt(sock, ZMQ_LAST_ENDPOINT, buf, &len) != 0) {
        std::fprintf(stderr, "zmq_getsockopt: %s\n", zmq_strerror(errno));
        zmq_close(sock);
        return nullptr;
    }
    out_ep = buf;
    return sock;
}

inline bool spawn_worker(int id, pid_t &out_pid, std::string &out_ep) {
    int pfd[2];
    if (pipe(pfd) != 0) {
        std::perror("pipe");
        return false;
    }
    pid_t pid = fork();
    if (pid < 0) {
        std::perror("fork");
        close(pfd[0]);
        close(pfd[1]);
        return false;
    }
    if (pid == 0) {
        close(pfd[0]);
        std::string s_id = std::to_string(id);
        std::string s_fd = std::to_string(pfd[1]);
        execl("./worker", "worker", s_id.c_str(), s_fd.c_str(), nullptr);
        std::perror("execl");
        _exit(1);
    }
    close(pfd[1]);
    std::string ep;
    char ch;
    while (read(pfd[0], &ch, 1) > 0) {
        if (ch == '\n') break;
        ep.push_back(ch);
    }
    close(pfd[0]);
    if (ep.empty()) {
        waitpid(pid, nullptr, 0);
        return false;
    }
    out_pid = pid;
    out_ep = ep;
    return true;
}

inline void reap_zombies() {
    while (waitpid(-1, nullptr, WNOHANG) > 0) {}
}

#endif
